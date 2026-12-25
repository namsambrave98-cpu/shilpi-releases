#include "materials_panel.hpp"

#include "file_dialog.hpp"
#include "prop_rows.hpp"
#include "settings.hpp"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/lighting.hpp>
#include <akriti/mapping.hpp>
#include <akriti/pictures.hpp>
#include <akriti/procedural.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <utility>

namespace ak::app {

using props::anglesOf;
using props::axesOf;

namespace {

render::MaterialPreviews* g_previews = nullptr;

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
float px() { return ImGui::GetFontSize() / 15.f; }
MaterialPtr libraryPtr(const RenderMaterial& m) { return MaterialPtr(MaterialPtr{}, &m); }

void drawPicture(ImDrawList* dl, const Document& doc, const MaterialPtr& m, ImVec2 at, float size, float round = 4) {
  auto p = g_previews ? g_previews->get(doc, m) : render::MaterialPreviews::Picture{};
  if (p.view) dl->AddImageRounded(ImTextureRef(ImTextureID(p.view)), at, {at.x + size, at.y + size}, {p.u0, p.v0}, {p.u1, p.v1}, IM_COL32_WHITE, round);
  else if (m) dl->AddRectFilled(at, {at.x + size, at.y + size}, IM_COL32(m->base.r, m->base.g, m->base.b, 255), round);
}

// One line of a list: picture and name.
bool row(const Document& doc, const MaterialPtr& m, bool on, const char* id) {
  const float h = ImGui::GetFontSize() * 1.7f;
  ImGui::PushID(id);
  ImVec2 at = ImGui::GetCursorScreenPos();
  bool hit = ImGui::Selectable("##m", on, 0, {0, h});
  if (ImGui::IsItemVisible()) {
    drawPicture(ImGui::GetWindowDrawList(), doc, m, {at.x + 1, at.y + 1}, h - 2, 3);
    ImGui::GetWindowDrawList()->AddText({at.x + h + 6 * px(), at.y + (h - ImGui::GetFontSize()) / 2}, ImGui::GetColorU32(ImGuiCol_Text), m->name.c_str());
  }
  ImGui::PopID();
  return hit;
}

bool colorEdit(const char* label, Color& c) {
  float f[3] = {c.r / 255.f, c.g / 255.f, c.b / 255.f};
  if (!ImGui::ColorEdit3(label, f, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel)) return false;
  auto b = [](float x) { return std::uint8_t(std::lround(std::clamp(x, 0.f, 1.f) * 255)); };
  c = Color{b(f[0]), b(f[1]), b(f[2])};
  return true;
}
// 0..1 shown as a percentage, as Rhino does.
bool percent(const char* label, float& v, bool turned = false) {
  float p = (turned ? 1 - v : v) * 100;
  if (!ImGui::SliderFloat(label, &p, 0, 100, "%.0f %%", ImGuiSliderFlags_AlwaysClamp)) return false;
  v = turned ? 1 - p / 100 : p / 100;
  return true;
}
bool number(const char* label, double& v, float speed, const char* fmt, double lo = -1e9, double hi = 1e9) {
  return ImGui::DragScalar(label, ImGuiDataType_Double, &v, speed, &lo, &hi, fmt, ImGuiSliderFlags_AlwaysClamp);
}
void hint(const char* t) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", t);
}
// Two fields side by side with one label after them.
struct Pair {
  explicit Pair(const char* label) : label_(label) {
    ImGui::PushID(label);
    w_ = (ImGui::CalcItemWidth() - ImGui::GetStyle().ItemInnerSpacing.x) / 2;
    ImGui::SetNextItemWidth(w_);
  }
  void next() {
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::SetNextItemWidth(w_);
  }
  ~Pair() {
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted(label_);
    ImGui::PopID();
  }
  const char* label_;
  float w_;
};

// The person's own library: a folder of .akm files beside the settings.
std::filesystem::path mineFolder() {
  const auto p = settingsFolder() / "Materials";
  std::error_code ec;
  std::filesystem::create_directories(p, ec);
  return p;
}
std::string utf8Of(const std::filesystem::path& p) {
  const auto u = p.u8string();
  return std::string(u.begin(), u.end());
}

const std::vector<FileFilter> kPictures = {{"Pictures", pictures::extensions()}};

}  // namespace

bool materialList(Document& doc, std::string& id, const char* none) {
  static std::string find;
  if (ImGui::IsWindowAppearing()) find.clear(), ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x, 200 * px()));
  ImGui::InputTextWithHint("##find", "Find a material", &find);
  const std::string f = lower(find);
  auto fits = [&](const std::string& n) { return f.empty() || lower(n).find(f) != std::string::npos; };
  bool done = false;
  ImGui::BeginChild("##list", {std::max(ImGui::GetContentRegionAvail().x, 230 * px()), 300 * px()});
  if (none && fits(none) && ImGui::Selectable(none, id.empty())) id.clear(), done = true;
  bool head = false;
  const auto own = doc.state().materials;
  for (auto& m : own) {
    if (!fits(m->name)) continue;
    if (!head) ImGui::SeparatorText("In this document"), head = true;
    if (row(doc, m, m->id == id, m->id.c_str())) id = m->id, done = true;
  }
  std::string group;
  for (auto& m : materialLibrary()) {
    if (!fits(m.name) && !fits(m.group)) continue;
    if (m.group != group) ImGui::SeparatorText((group = m.group).c_str());
    if (row(doc, libraryPtr(m), false, m.name.c_str())) id = ensureMaterial(doc, m.name), done = true;
  }
  ImGui::EndChild();
  return done;
}

bool materialCombo(const char* label, Document& doc, std::string& id, const char* none) {
  auto m = documentMaterial(doc, id);
  bool done = false;
  ImGui::SetNextWindowSizeConstraints({240 * px(), 0}, {FLT_MAX, FLT_MAX});
  if (ImGui::BeginCombo(label, m ? m->name.c_str() : none, ImGuiComboFlags_HeightLargest)) {
    done = materialList(doc, id, none);
    if (done) ImGui::CloseCurrentPopup();
    ImGui::EndCombo();
  }
  return done;
}

MaterialsPanel::MaterialsPanel(Document& doc, render::Gpu& gpu, const render::SceneCache& cache, Host host)
    : doc_(doc), host_(std::move(host)), handles_(doc), uv_(doc, gpu, {host_.print, host_.run}),
      refresh_([&cache] { cache.materials().refresh(); }), previews_(std::make_unique<render::MaterialPreviews>(gpu)),
      bigCache_(std::make_unique<render::SceneCache>(gpu, &cache)), big_(std::make_unique<render::ViewportRenderer>(gpu, *bigCache_)) {
  g_previews = previews_.get();
  ImGui::GetIO().ConfigDragClickToInputText = true;  // click a number to type it, drag to slide it
}
MaterialsPanel::~MaterialsPanel() { g_previews = nullptr; }

void MaterialsPanel::newFrame() {
  previews_->newFrame();
  // A drag in the editor ends when the mouse lets go: that is one step for Undo.
  if (editing_ && !ImGui::IsAnyItemActive()) {
    editing_ = false;
    if (doc_.inTransaction()) doc_.commit();
  }
}

void MaterialsPanel::guard(const std::function<void()>& f) {
  try {
    f();
  } catch (const std::exception& e) {
    host_.print(e.what());
  }
}

void MaterialsPanel::assign(const std::string& id) {
  std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
  if (ids.empty()) return host_.print("Select objects first, then assign the material; or drag it onto an object");
  assignMaterial(doc_, ids, id);
  host_.showRendered();
  auto m = documentMaterial(doc_, id);
  host_.print((m ? "Material " + m->name : "Material by layer") + " on " + std::to_string(ids.size()) + " object(s)");
}

// ---- the tab --------------------------------------------------------------------------------------

void MaterialsPanel::toolbar() {
  if (ImGui::Button("New")) ImGui::OpenPopup("new");
  hint("Make a new material");
  if (ImGui::BeginPopup("new")) {
    for (auto& t : materialTypes())
      if (ImGui::MenuItem(t.c_str()))
        guard([&] {
          RenderMaterial m = newMaterial(t);
          current_ = addMaterial(doc_, m);
          if (t == "Picture") {
            RenderMaterial k = *documentMaterial(doc_, current_);
            pickPicture(k, TexSlot::Color);
          }
        });
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Library")) libraryOpen_ = libraryFront_ = true;
  hint(AK_APP_NAME "'s own materials: wood, stone, brick, tiles, metal, glass, paint, fabric ...");
  ImGui::SameLine();
  if (ImGui::Button("...")) ImGui::OpenPopup("more");
  if (ImGui::BeginPopup("more")) {
    if (ImGui::MenuItem("Import from file..."))
      if (std::string p = openFileDialog("Import material", {{AK_APP_NAME " material", {"akm"}}}); !p.empty())
        guard([&] { current_ = addMaterial(doc_, loadMaterialFile(doc_, p)); });
    if (ImGui::MenuItem("From a folder of pictures..."))
      if (std::string p = openFileDialog("One of the pictures", kPictures); !p.empty())
        guard([&] {
          // All that stand beside it and begin with the same word.
          const std::size_t cut = p.find_last_of("/\\") + 1;
          std::vector<std::string> files, left;
          const std::string name = p.substr(cut), word = name.substr(0, name.find_first_of("_-. "));
          std::error_code ec;
          for (auto& e : std::filesystem::directory_iterator(std::filesystem::u8path(cut ? p.substr(0, cut) : "."), ec)) {
            const std::string n = e.path().filename().u8string().empty() ? "" : std::string(reinterpret_cast<const char*>(e.path().filename().u8string().c_str()));
            std::string x = n.substr(std::min(n.size(), n.find_last_of('.') + 1));
            const auto& known = pictures::extensions();
            if (n.compare(0, word.size(), word) == 0 && std::find(known.begin(), known.end(), lower(x)) != known.end()) files.push_back(p.substr(0, cut) + n);
          }
          Transaction t(doc_, "Material from pictures");
          current_ = addMaterial(doc_, materialFromPictures(doc_, files, left));
          for (auto& f : left) host_.print("Not used: " + f);
        });
    hint("Colour, roughness, metallic, normal ... as they are downloaded: choose one, the rest beside it are found by their names");
    if (ImGui::MenuItem("Delete unused materials"))
      guard([&] {
        host_.print(std::to_string(deleteUnusedMaterials(doc_)) + " material(s) deleted");
      });
    if (ImGui::MenuItem("Merge identical materials")) host_.run("RenderMergeIdenticalMaterials");
    if (ImGui::MenuItem("List pictures used")) host_.run("RenderReportImageFiles");
    if (ImGui::MenuItem("Read pictures again")) host_.run("RefreshAllTextures");
    ImGui::Separator();
    ImGui::MenuItem("Only those in use", nullptr, &onlyUsed_);
    ImGui::MenuItem("Only those the selection shows", nullptr, &onlyPicked_);
    ImGui::SliderFloat("Picture size", &cell_, 44, 120, "%.0f");
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##find", "Find", &find_);
}

void MaterialsPanel::grid() {
  const float s = px(), size = cell_ * s, pad = 5 * s, step = size + pad;
  const auto all = doc_.state().materials;
  const int across = std::max(1, int((ImGui::GetContentRegionAvail().x + pad - ImGui::GetStyle().ScrollbarSize) / step));
  int k = 0;
  const std::string f = lower(find_);
  std::string del, dup;
  // Looked up again only when the document changed.
  if (usedAt_ != doc_.contentCounter()) {
    usedAt_ = doc_.contentCounter(), used_ = materialsInUse(doc_), lost_.clear();
    for (auto& m : all)
      for (auto& t : m->tex)
        if (t.pattern == TexturePattern::Image && !doc_.state().pictures.count(t.image) && !pictureBytes(doc_, t.image)) lost_.insert(m->id);
  }
  const auto& used = used_;
  std::set<std::string> picked;
  for (auto ref : doc_.selection())
    if (auto o = doc_.get(refObject(ref))) {
      if (auto q = materialOf(doc_, *o)) picked.insert(q->id);
      for (auto& [face, id] : o->faceMaterials) picked.insert(id);
    }
  for (auto& m : all) {
    if (!f.empty() && lower(m->name).find(f) == std::string::npos && lower(m->notes).find(f) == std::string::npos) continue;
    if (onlyUsed_ && !used.count(m->id)) continue;
    if (onlyPicked_ && !picked.count(m->id)) continue;
    if (k++ % across) ImGui::SameLine(0, pad);
    ImGui::PushID(m->id.c_str());
    ImGui::BeginGroup();
    ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("cell", {size, size + ImGui::GetTextLineHeight() + 2 * s})) current_ = m->id;
    const bool hot = ImGui::IsItemHovered(), on = m->id == current_;
    if (hot && ImGui::IsMouseDoubleClicked(0)) assign(m->id);
    if (ImGui::IsItemVisible()) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      drawPicture(dl, doc_, m, at, size);
      if (on || hot) dl->AddRect(at, {at.x + size, at.y + size}, on ? IM_COL32(240, 140, 40, 255) : IM_COL32(255, 255, 255, 120), 4, 0, on ? 2.5f * s : 1.f * s);
      // A dot marks materials that something in the model shows.
      if (used.count(m->id)) dl->AddCircleFilled({at.x + size - 8 * s, at.y + 8 * s}, 3.5f * s, IM_COL32(90, 200, 110, 255));
      // An orange ring: the selection shows it. A red corner: a picture of it can't be found.
      if (picked.count(m->id)) dl->AddCircle({at.x + size - 8 * s, at.y + 8 * s}, 6 * s, IM_COL32(240, 140, 40, 255), 0, 1.5f * s);
      if (lost_.count(m->id)) dl->AddTriangleFilled(at, {at.x + 14 * s, at.y}, {at.x, at.y + 14 * s}, IM_COL32(230, 60, 50, 255));
      ImGui::PushClipRect({at.x, at.y + size}, {at.x + size, at.y + size + ImGui::GetTextLineHeight() + 3 * s}, true);
      dl->AddText({at.x + 1, at.y + size + 1 * s}, ImGui::GetColorU32(on ? ImGuiCol_Text : ImGuiCol_TextDisabled), m->name.c_str());
      ImGui::PopClipRect();
    }
    hint((m->name + (lost_.count(m->id) ? "\nA picture of it can't be found: List pictures used says which" : "") + "\nDrag it onto an object, or double-click to give it to the selection").c_str());
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
      ImGui::SetDragDropPayload("AK_MATERIAL", m->id.c_str(), m->id.size() + 1);
      ImVec2 c = ImGui::GetCursorScreenPos();
      ImGui::Dummy({48 * s, 48 * s});
      drawPicture(ImGui::GetWindowDrawList(), doc_, m, c, 48 * s);
      ImGui::TextUnformatted(m->name.c_str());
      ImGui::EndDragDropSource();
    }
    if (ImGui::BeginPopupContextItem("menu")) {
      current_ = m->id;
      if (ImGui::MenuItem("Assign to selection", nullptr, false, !doc_.selection().empty())) assign(m->id);
      if (ImGui::BeginMenu("Assign to layer")) {
        for (auto& l : doc_.state().layers)
          if (ImGui::MenuItem((doc_.layerPath(l.id) + "##" + std::to_string(l.id)).c_str(), nullptr, l.material == m->id)) {
            assignMaterialToLayer(doc_, l.id, m->id);
            host_.showRendered();
            break;
          }
        ImGui::EndMenu();
      }
      if (ImGui::MenuItem("Assign to the ground")) guard([&] {
          auto g = lighting::ground(doc_);
          g.on = true, g.material = m->id;
          lighting::setGround(doc_, g);
          host_.showRendered();
        });
      if (ImGui::MenuItem("Select objects that show it")) doc_.selectOnly(objectsWithMaterial(doc_, m->id));
      ImGui::Separator();
      if (ImGui::MenuItem("Duplicate")) dup = m->id;
      if (ImGui::MenuItem("Save to file..."))
        if (std::string p = saveFileDialog("Save material", {{AK_APP_NAME " material", {"akm"}}}, m->name + ".akm"); !p.empty()) guard([&] { saveMaterialFile(doc_, *m, p); });
      if (ImGui::MenuItem("Add to my library"))
        guard([&] {
          std::string file = m->name;
          for (char& c : file)
            if (std::strchr("/\\:*?\"<>|", c)) c = '_';
          saveMaterialFile(doc_, *m, utf8Of(mineFolder() / std::filesystem::u8path(file + ".akm")));
          mineRead_ = false;
          host_.print("Material " + m->name + " is in the library now, under Yours, for every file");
        });
      if (ImGui::MenuItem("Delete")) del = m->id;
      ImGui::EndPopup();
    }
    ImGui::EndGroup();
    ImGui::PopID();
  }
  if (!dup.empty())
    if (auto m = documentMaterial(doc_, dup)) {
      RenderMaterial n = *m;
      n.id.clear();
      current_ = addMaterial(doc_, n);
    }
  if (!del.empty()) deleteMaterial(doc_, del);
  if (all.empty()) {
    ImGui::TextWrapped("No materials in this document yet. Open the library, or make a new one.");
    if (ImGui::Button("Open the library")) libraryOpen_ = libraryFront_ = true;
  } else if (!k) {
    ImGui::TextDisabled("Nothing by that name");
  }
}

void MaterialsPanel::draw() {
  toolbar();
  const float s = px();
  const bool has = documentMaterial(doc_, current_) != nullptr;
  static float share = 0.32f;
  const float room = ImGui::GetContentRegionAvail().y;
  ImGui::BeginChild("grid", {0, has ? room * share : 0});
  grid();
  ImGui::EndChild();
  if (!has) return;
  // Drag the line to give the list or the editor more room.
  ImGui::InvisibleButton("split", {-1, 6 * s});
  if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
  if (ImGui::IsItemActive()) share = std::clamp(share + ImGui::GetIO().MouseDelta.y / std::max(room, 1.f), 0.12f, 0.8f);
  ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  ImGui::GetWindowDrawList()->AddLine({a.x, (a.y + b.y) / 2}, {b.x, (a.y + b.y) / 2}, ImGui::GetColorU32(ImGuiCol_Separator), 2 * s);
  ImGui::BeginChild("editor");
  editor();
  ImGui::EndChild();
}

// ---- the editor -------------------------------------------------------------------------------------

void MaterialsPanel::preview(const RenderMaterial& m) {
  const float w = ImGui::GetContentRegionAvail().x, h = std::min(w * 0.55f, 190 * px());
  const float k = ImGui::GetIO().DisplayFramebufferScale.x;
  big_->resize(std::uint32_t(std::max(8.f, w * k)), std::uint32_t(std::max(8.f, h * k)));
  auto now = documentMaterial(doc_, m.id);
  static int shapeShown = -1;
  const auto made = render::MaterialPreviews::parts(doc_, m);
  if (now != bigShown_ || shapeShown != bigShape_ || made != bigParts_) {
    bigParts_ = made;
    render::MaterialPreviews::scene(bigScene_, doc_, m, render::MaterialPreviews::Shape(bigShape_));
    bigShown_ = now, shapeShown = bigShape_;
  }
  auto opt = render::MaterialPreviews::options();
  opt.waitForTextures = false;
  big_->render(bigScene_, render::MaterialPreviews::camera(bigScene_, double(w) / h), opt);
  ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::Dummy({w, h});
  ImGui::GetWindowDrawList()->AddImageRounded(ImTextureRef(ImTextureID(big_->colorView())), at, {at.x + w, at.y + h}, {0, 0}, {big_->uvRight(), big_->uvBottom()},
                                              IM_COL32_WHITE, 5);
  ImGui::SetCursorScreenPos({at.x + 6 * px(), at.y + h - ImGui::GetFrameHeight() - 5 * px()});
  const char* names[] = {"Ball", "Cube", "Cylinder"};
  ImGui::SetNextItemWidth(90 * px());
  ImGui::Combo("##shape", &bigShape_, names, 3);
  ImGui::SetCursorScreenPos({at.x, at.y + h + ImGui::GetStyle().ItemSpacing.y});
}

void MaterialsPanel::pickPicture(RenderMaterial& m, TexSlot slot) {
  std::string p = openFileDialog("Picture for " + std::string(slot == TexSlot::Color ? "Colour" : texSlotName(slot)), kPictures);
  if (p.empty()) return;
  guard([&] {
    Transaction tx(doc_, "Texture picture");
    std::string name = keepPicture(doc_, p);
    auto& t = m.slot(slot);
    if (t.pattern != TexturePattern::Image) {
      // A brick's or a tile's size says nothing about a picture.
      TextureMap2D k;
      k.width = 1000, k.amount = t.used() ? t.amount : k.amount, k.projection = t.projection, k.channel = t.channel;
      t = k;
    }
    t.pattern = TexturePattern::Image;
    t.image = name;
    doc_.editMaterials("Texture picture", [&](Document::State& st) {
      for (auto& x : st.materials)
        if (x->id == m.id) x = std::make_shared<const RenderMaterial>(m);
    });
  });
}

bool MaterialsPanel::textureEditor(RenderMaterial& m, TexSlot slot) {
  TextureMap2D& t = m.slot(slot);
  bool ch = false;
  ImGui::PushID(int(slot));
  std::string what = !t.used() ? "None" : t.pattern == TexturePattern::Image ? (t.image.empty() ? "Picture" : t.image.substr(t.image.find_last_of("/\\") + 1)) : patternName(t.pattern);
  // The line with what is there, an on switch, and how much it counts.
  if (t.used()) {
    ch |= ImGui::Checkbox("##on", &t.on);
    hint("Texture on or off");
    ImGui::SameLine();
  }
  ImGui::SetNextItemWidth(t.used() ? ImGui::CalcItemWidth() - ImGui::GetFrameHeightWithSpacing() : ImGui::CalcItemWidth());
  if (ImGui::BeginCombo(slot == TexSlot::Color ? "Colour" : texSlotName(slot), what.c_str(), ImGuiComboFlags_HeightLarge)) {
    if (ImGui::Selectable("None", !t.used())) t = {}, ch = true;
    if (ImGui::Selectable("Picture...", t.pattern == TexturePattern::Image)) {
      ImGui::EndCombo();
      ImGui::PopID();
      pickPicture(m, slot);
      return false;  // stored already
    }
    ImGui::SeparatorText("Patterns");
    for (int k = 1; k < int(TexturePattern::Image); ++k) {
      auto p = TexturePattern(k);
      if (!ImGui::Selectable(patternName(p), t.pattern == p)) continue;
      const bool fresh = !t.used();
      t.pattern = p;
      if (fresh) {
        t.a = slot == TexSlot::Color ? m.base : Color{255, 255, 255};
        t.b = slot == TexSlot::Color ? Color{std::uint8_t(m.base.r * 0.55), std::uint8_t(m.base.g * 0.55), std::uint8_t(m.base.b * 0.55)} : Color{0, 0, 0};
      }
      t.width = p == TexturePattern::Brick ? 230 : p == TexturePattern::Tiles ? 600 : patternHasCells(p) ? 100 : p == TexturePattern::Wood ? 1200 : 600;
      t.height = p == TexturePattern::Brick ? 75 : 0;
      t.joint = p == TexturePattern::Brick ? 10 : p == TexturePattern::Tiles ? 3 : 0;
      t.alongGrain = patternHasGrain(p);
      ch = true;
    }
    ImGui::EndCombo();
  }
  if (!t.used()) {
    ImGui::PopID();
    return ch;
  }
  if (!ImGui::TreeNodeEx("Settings", slot == TexSlot::Color ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
    ImGui::PopID();
    return ch;
  }
  if (t.pattern != TexturePattern::Image && slot != TexSlot::Bump) {
    ch |= colorEdit("##a", t.a);
    ImGui::SameLine();
    ch |= colorEdit("Colours", t.b);
    ImGui::SameLine();
    if (ImGui::SmallButton("Swap")) std::swap(t.a, t.b), ch = true;
  } else if (t.pattern == TexturePattern::Image && ImGui::SmallButton("Other picture...")) {
    pickPicture(m, slot);
    ImGui::TreePop();
    ImGui::PopID();
    return false;
  }
  float amount = float(t.amount);
  if (percent("Amount", amount)) t.amount = amount, ch = true;
  if (slot == TexSlot::Bump) {
    if (t.pattern == TexturePattern::Image) ch |= ImGui::Checkbox("Normal map", &t.normalMap);
    if (!t.normalMap) ch |= number("Depth (mm)", t.depth, 0.01f, "%.3g", 0, 1000);
  }
  const char* how[] = {"Real size", "Real size, from above", "Fitted to the mapping"};
  int pr = int(t.projection);
  if (ImGui::Combo("Laid", &pr, how, 3)) {
    // Moving to a channel starts with the picture once over the mapping, as Rhino does.
    if (pr == 2 && t.projection != TexProjection::Channel) t.realSize = false;
    t.projection = TexProjection(pr), ch = true;
  }
  hint("Real size: laid on every side of a part along its own axes, or by the part's mapping once it has one.\nFitted: stretched over the part's mapping, or over each surface where there is none.");
  if (t.projection != TexProjection::Flat) {
    ch |= ImGui::InputInt("Channel", &t.channel);
    t.channel = std::clamp(t.channel, t.projection == TexProjection::Box ? 0 : 1, 99999);
    if (t.projection == TexProjection::Box) hint("The mapping channel that places it, once the part has one.\n0: always by the part's own axes, whatever mappings it has.");
  }
  if (t.projection == TexProjection::Channel) {
    ch |= ImGui::Checkbox("Sizes in mm", &t.realSize);
    hint("On: the size below is the real size on the part.\nOff: the picture is fitted to the mapping and repeated.");
  }
  const bool cells = patternHasCells(t.pattern);
  if (atRealSize(t)) {
    if (cells) {
      Pair p(t.pattern == TexturePattern::Brick ? "Brick (mm)" : t.pattern == TexturePattern::Tiles ? "Tile (mm)" : "Cell (mm)");
      double h = t.height;
      if (h <= 0) {
        double w1, h1, j = t.joint;
        TextureMap2D q = t;
        repeatSize(q, 0, 0, w1, h1);
        (void)j;
        h = t.width;
      }
      ch |= number("##w", t.width, 1, "%.5g", 0.1, 1e6);
      p.next();
      if (number("##h", h, 1, "%.5g", 0.1, 1e6)) t.height = h, ch = true;
    } else {
      Pair p("Size (mm)");
      const double keep = t.width;
      if (number("##w", t.width, 2, "%.5g", 0.1, 1e6)) {
        if (t.height > 0 && keep > 0) t.height *= t.width / keep;  // in proportion; set the height for another shape
        ch = true;
      }
      hint("Width of one repeat; the height follows in proportion");
      p.next();
      double h = t.height;
      if (number("##h", h, 2, h > 0 ? "%.5g" : "in proportion", 0, 1e6)) t.height = h, ch = true;
      hint("Height of one repeat, 0 = in proportion");
    }
    if (t.pattern == TexturePattern::Brick || t.pattern == TexturePattern::Tiles) ch |= number("Joint (mm)", t.joint, 0.1f, "%.4g", 0, 1000);
  }
  {
    Pair p("Repeat");
    ch |= number("##u", t.repeatU, 0.02f, "%.4g", -1e4, 1e4);
    p.next();
    ch |= number("##v", t.repeatV, 0.02f, "%.4g", -1e4, 1e4);
    if (t.repeatU == 0) t.repeatU = 1;
    if (t.repeatV == 0) t.repeatV = 1;
  }
  {
    Pair p(atRealSize(t) ? "Offset (mm)" : "Offset");
    const float sp = atRealSize(t) ? 1.f : 0.005f;
    ch |= number("##u", t.offsetU, sp, "%.5g");
    p.next();
    ch |= number("##v", t.offsetV, sp, "%.5g");
  }
  ch |= number("Rotation (deg)", t.rotation, 0.5f, "%.5g", -3600, 3600);
  if (t.projection == TexProjection::Box) {
    ch |= ImGui::Checkbox("Along the length of the part", &t.alongGrain);
    hint("The grain runs along each part's longest side.\nGrainDirection turns it on single parts.");
  }
  ch |= ImGui::Checkbox("Repeats", &t.repeat);
  ImGui::SameLine();
  ch |= ImGui::Checkbox("Mirrored", &t.mirror);
  if (t.pattern == TexturePattern::Image) {
    ch |= ImGui::Checkbox("Grey", &t.grayscale);
    ImGui::SameLine();
  }
  ch |= ImGui::Checkbox("Inverted", &t.invert);
  if (t.pattern == TexturePattern::Image && slot == TexSlot::Color) {
    ImGui::SameLine();
    ch |= ImGui::Checkbox("See-through parts", &t.useAlpha);
    hint("The picture's transparent parts are holes");
  }
  if (t.pattern == TexturePattern::Image && ImGui::TreeNode("Adjust the picture")) {
    ch |= ImGui::Checkbox("Smooth", &t.smooth);
    hint("Off: its pixels stay squares when seen close");
    ch |= number("Gamma", t.gamma, 0.01f, "%.3g", 0.05, 10);
    ch |= number("Multiply", t.multiply, 0.01f, "%.3g", 0, 100);
    ch |= number("Gain", t.gain, 0.005f, "%.3g", 0.01, 0.99);
    hint("Contrast about the middle; 0.5 changes nothing");
    if (!t.normalMap || slot != TexSlot::Bump) {
      ch |= number("Saturation", t.saturation, 0.01f, "%.3g", 0, 10);
      ch |= number("Hue (deg)", t.hue, 0.5f, "%.4g", -360, 360);
    }
    {
      Pair p("Values from, to");
      ch |= number("##lo", t.low, 0.005f, "%.3g", 0, 1);
      p.next();
      ch |= number("##hi", t.high, 0.005f, "%.3g", 0, 1);
    }
    if (slot == TexSlot::Color) {
      ch |= ImGui::Checkbox("One colour is a hole", &t.mask);
      if (t.mask) {
        ch |= colorEdit("That colour", t.maskColor);
        float near = float(t.maskTolerance);
        if (percent("Tolerance", near)) t.maskTolerance = near, ch = true;
      }
    }
    if (t.adjusted() && ImGui::SmallButton("As the file is")) {
      const TextureMap2D d;
      t.gamma = d.gamma, t.multiply = d.multiply, t.gain = d.gain, t.saturation = d.saturation, t.hue = d.hue, t.low = d.low, t.high = d.high, t.mask = false, ch = true;
    }
    ImGui::TreePop();
  }
  if (slot != TexSlot::Color && m.slot(TexSlot::Color).used() && ImGui::SmallButton("Same size and place as the colour")) {
    const auto& c = m.slot(TexSlot::Color);
    t.projection = c.projection, t.channel = c.channel, t.realSize = c.realSize, t.width = c.width, t.height = c.height, t.joint = c.joint;
    t.offsetU = c.offsetU, t.offsetV = c.offsetV, t.repeatU = c.repeatU, t.repeatV = c.repeatV, t.rotation = c.rotation;
    t.alongGrain = c.alongGrain, t.mirror = c.mirror, t.repeat = c.repeat;
    ch = true;
  }
  ImGui::TreePop();
  ImGui::PopID();
  return ch;
}

void MaterialsPanel::editor() {
  auto cur = documentMaterial(doc_, current_);
  if (!cur) return;
  RenderMaterial m = *cur;
  const float s = px();
  preview(m);
  if (ImGui::Button("Assign to selection")) assign(m.id);
  ImGui::SameLine();
  if (ImGui::Button("To layer")) ImGui::OpenPopup("layer");
  if (ImGui::BeginPopup("layer")) {
    for (auto& l : doc_.state().layers)
      if (ImGui::MenuItem((doc_.layerPath(l.id) + "##" + std::to_string(l.id)).c_str(), nullptr, l.material == m.id)) {
        assignMaterialToLayer(doc_, l.id, m.id);
        host_.showRendered();
        break;
      }
    ImGui::EndPopup();
  }
  ImGui::PushItemWidth(-118 * s);
  bool ch = false;
  std::string name = m.name;
  if (ImGui::InputText("Name", &name, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll) || ImGui::IsItemDeactivatedAfterEdit())
    if (name != m.name && !name.empty()) m.name = freeMaterialName(doc_, name), ch = true;
  if (ImGui::BeginCombo("Type", m.type.c_str())) {
    for (auto& t : materialTypes())
      if (ImGui::Selectable(t.c_str(), t == m.type)) {
        const auto lost = changeMaterialType(m, t);
        std::string said;
        for (auto& x : lost) said += (said.empty() ? "" : ", ") + x;
        if (!said.empty()) host_.print(t + " has no place for: " + said + ". Undo brings it back");
        ch = true;
      }
    ImGui::EndCombo();
  }
  const std::string& T = m.type;
  const bool all = T == "PBR" || T == "Custom";
  const Color wasBase = m.base;
  if (m.isPair()) {
    const bool blend = m.isBlend();
    for (auto [label, id] : {std::pair{blend ? "Under" : "Front", &m.first}, std::pair{blend ? "Over" : "Back", &m.second}}) {
      std::string pick = *id;
      if (materialCombo(label, doc_, pick, "(none)") && pick != *id) {
        // One can't be made of itself, however far down.
        std::set<std::string> in{pick};
        std::vector<std::string> todo{pick};
        while (!todo.empty()) {
          auto q = documentMaterial(doc_, todo.back());
          todo.pop_back();
          if (q && q->isPair())
            for (auto& k : {q->first, q->second})
              if (in.insert(k).second) todo.push_back(k);
        }
        if (in.count(m.id)) host_.print("That one is made of this one already");
        else *id = pick, ch = true;
      }
      ImGui::PushID(label);
      ImGui::BeginDisabled(!documentMaterial(doc_, *id));
      if (ImGui::SmallButton("Edit it")) current_ = *id;
      ImGui::EndDisabled();
      ImGui::PopID();
    }
    if (blend) {
      ch |= percent("Mix", m.mix);
      hint("How much of the one over shows");
      ImGui::SeparatorText("Where (white: the one over)");
      ch |= textureEditor(m, TexSlot::Opacity);
    } else {
      hint("The front is the side the surface's direction arrows point from. ShowDir shows them, Flip turns them.");
    }
  } else if (T != "Emission" && T != "Picture" && colorEdit("Colour", m.base)) {
    ch = true;
    // A pattern over the colour goes with it: its own two colours keep their difference.
    auto& t = m.slot(TexSlot::Color);
    if (t.used() && t.pattern != TexturePattern::Image) {
      auto shift = [&](Color& c) {
        auto k = [](int v, int now, int was) { return std::uint8_t(std::clamp(int(std::lround(v * double(now + 8) / (was + 8))), 0, 255)); };
        c = Color{k(c.r, m.base.r, wasBase.r), k(c.g, m.base.g, wasBase.g), k(c.b, m.base.b, wasBase.b)};
      };
      shift(t.a), shift(t.b);
    }
  }
  if (all || T == "Metal" || T == "Plastic" || T == "Paint" || T == "Glass" || T == "Gem") ch |= percent(T == "Glass" || T == "Gem" ? "Clarity" : "Gloss", m.roughness, true);
  if (all) ch |= percent("Metallic", m.metallic);
  if (all || T == "Plastic" || T == "Paint" || T == "Picture") ch |= percent("Reflectivity", m.reflectivity);
  if (all || T == "Glass" || T == "Gem" || T == "Plastic" || T == "Picture") ch |= percent("Transparency", m.opacity, true);
  if (T == "Glass" || T == "Gem" || (all && m.opacity < 0.99f)) {
    bool own = m.opacityRoughness >= 0;
    if (ImGui::Checkbox("Clearness of its own", &own)) m.opacityRoughness = own ? m.roughness : -1, ch = true;
    hint("How sharp things look through it, apart from how sharp they look in it: frosted from behind, polished in front");
    if (own) ch |= percent("Clearness", m.opacityRoughness, true);
  }
  if (all) {
    ch |= percent("Tinted reflections", m.specularTint);
    hint("Reflections take the colour instead of staying white");
  }
  if (T == "Glass" || T == "Gem" || (all && m.opacity < 0.99f)) {
    ch |= ImGui::SliderFloat("Refraction (IOR)", &m.ior, 1.f, 2.5f, "%.2f");
    hint("Glass 1.52, water 1.33, diamond 2.42");
  }
  if (all || T == "Paint") {
    ch |= percent("Lacquer", m.clearcoat);
    hint("A clear coat on top: varnished wood, car paint");
    if (m.clearcoat > 0) ch |= percent("Lacquer gloss", m.clearcoatRoughness, true);
  }
  if (all) {
    ch |= percent("Sheen", m.sheen);
    hint("The soft glow of cloth and velvet");
    if (m.sheen > 0) ch |= percent("Sheen in its colour", m.sheenTint);
    ch |= percent("Light inside", m.subsurface);
    hint("Light goes in and comes out again: wax, skin, milk, thin leaves");
    if (m.subsurface > 0) ch |= colorEdit("Colour inside", m.subsurfaceColor);
  }
  if (all || T == "Metal") {
    ch |= percent("Brushed", m.anisotropy);
    hint("Highlights are stretched one way, as on brushed steel. They run along the part's grain; GrainDirection turns it.");
    if (m.anisotropy > 0) {
      float deg = m.anisotropyTurn * 360;
      if (ImGui::SliderFloat("Brushed towards", &deg, 0, 360, "%.0f\xC2\xB0", ImGuiSliderFlags_AlwaysClamp)) m.anisotropyTurn = deg / 360, ch = true;
    }
  }
  if (all || T == "Emission") {
    ch |= colorEdit("Glow", m.emission);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80 * s);
    ch |= ImGui::DragFloat("Strength", &m.emissionStrength, 0.05f, 0, 100, "%.2f");
  }
  if (all || T == "Picture") {
    ch |= ImGui::Checkbox("Flat, without light", &m.unlit);
    hint("Exactly its own colours, whatever the light: for screens, backdrops and drawings");
  }
  if (!m.isPair()) ImGui::SeparatorText("Textures");
  if (T != "Emission" && !m.isPair()) ch |= textureEditor(m, TexSlot::Color);
  if (T != "Emission" && T != "Glass" && T != "Gem" && !m.isPair()) ch |= textureEditor(m, TexSlot::Bump);
  if (T == "Metal" || T == "Plastic" || T == "Paint") ch |= textureEditor(m, TexSlot::Roughness);
  if (T == "Plastic" || T == "Picture") ch |= textureEditor(m, TexSlot::Opacity);
  if (all) {
    ch |= textureEditor(m, TexSlot::Roughness);
    ch |= textureEditor(m, TexSlot::Metallic);
    ch |= textureEditor(m, TexSlot::Opacity);
  }
  if (all || T == "Emission") ch |= textureEditor(m, TexSlot::Emission);
  if (ImGui::CollapsingHeader("Notes")) ch |= ImGui::InputTextMultiline("##notes", &m.notes, {-1, 60 * s});
  ImGui::PopItemWidth();
  auto latest = documentMaterial(doc_, m.id);
  if (ch && latest == cur && !(m == *cur)) {
    if (!editing_ && ImGui::IsAnyItemActive()) doc_.begin("Edit material"), editing_ = true;
    doc_.editMaterials("Edit material", [&](Document::State& st) {
      for (auto& x : st.materials)
        if (x->id == m.id) x = std::make_shared<const RenderMaterial>(m);
    });
  }
}

// ---- the library --------------------------------------------------------------------------------------

void MaterialsPanel::library() {
  const float s = px();
  // Below the command line and the toolbars.
  ImGui::SetNextWindowPos({90 * s, 200 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize({640 * s, 480 * s}, ImGuiCond_FirstUseEver);
  if (libraryFront_) ImGui::SetNextWindowFocus(), libraryFront_ = false;
  if (!ImGui::Begin("Material library", &libraryOpen_)) return ImGui::End();
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##find", "Find: teak, brick, steel ...", &libraryFind_);
  const std::string f = lower(libraryFind_);
  ImGui::BeginChild("groups", {130 * s, 0}, ImGuiChildFlags_Borders);
  if (!mineRead_) readMine();
  if (ImGui::Selectable("Yours", f.empty() && libraryGroup_.empty())) libraryGroup_.clear(), libraryFind_.clear();
  hint("Materials you added to the library: right-click one in the panel, Add to my library");
  std::string g;
  for (auto& m : materialLibrary())
    if (m.group != g) {
      g = m.group;
      if (ImGui::Selectable(g.c_str(), f.empty() && g == libraryGroup_)) libraryGroup_ = g, libraryFind_.clear();
    }
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("items", {0, 0});
  const float size = 96 * s, pad = 8 * s;
  const int across = std::max(1, int((ImGui::GetContentRegionAvail().x + pad - ImGui::GetStyle().ScrollbarSize) / (size + pad)));
  int k = 0;
  std::string gone;
  for (auto& [mine, file] : mineFiles_) {
    const auto m = documentMaterial(mine_, mine);
    if (!m || (f.empty() ? !libraryGroup_.empty() : lower(m->name).find(f) == std::string::npos)) continue;
    if (k++ % across) ImGui::SameLine(0, pad);
    ImGui::PushID(file.c_str());
    ImGui::BeginGroup();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool hit = ImGui::InvisibleButton("cell", {size, size + ImGui::GetTextLineHeight() + 4 * s});
    const bool hot = ImGui::IsItemHovered();
    if (ImGui::IsItemVisible()) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      drawPicture(dl, mine_, m, at, size);
      if (hot) dl->AddRect(at, {at.x + size, at.y + size}, IM_COL32(255, 255, 255, 140), 4);
      ImGui::PushClipRect({at.x, at.y + size}, {at.x + size, at.y + size + ImGui::GetTextLineHeight() + 4 * s}, true);
      dl->AddText({at.x + 1, at.y + size + 2 * s}, ImGui::GetColorU32(ImGuiCol_Text), m->name.c_str());
      ImGui::PopClipRect();
    }
    hint(doc_.selection().empty() ? "Click to add it to the document" : "Click to give it to the selected objects");
    if (hit) guard([&] {
        current_ = bringMaterial(doc_, mine_.state(), mine);
        if (!doc_.selection().empty()) assign(current_);
        host_.openPanel();
      });
    if (ImGui::BeginPopupContextItem("mine")) {
      if (ImGui::MenuItem("Take out of the library")) gone = file;
      ImGui::EndPopup();
    }
    ImGui::EndGroup();
    ImGui::PopID();
  }
  if (!gone.empty()) {
    std::error_code ec;
    std::filesystem::rename(std::filesystem::u8path(gone), std::filesystem::u8path(gone + ".removed"), ec);   // can be brought back by its old name
    mineRead_ = false;
  }
  for (auto& m : materialLibrary()) {
    if (f.empty() ? m.group != libraryGroup_ : lower(m.name).find(f) == std::string::npos && lower(m.group).find(f) == std::string::npos) continue;
    if (k++ % across) ImGui::SameLine(0, pad);
    ImGui::PushID(m.name.c_str());
    ImGui::BeginGroup();
    ImVec2 at = ImGui::GetCursorScreenPos();
    const bool hit = ImGui::InvisibleButton("cell", {size, size + ImGui::GetTextLineHeight() + 4 * s});
    const bool hot = ImGui::IsItemHovered();
    if (ImGui::IsItemVisible()) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      drawPicture(dl, doc_, libraryPtr(m), at, size);
      if (hot) dl->AddRect(at, {at.x + size, at.y + size}, IM_COL32(255, 255, 255, 140), 4);
      ImGui::PushClipRect({at.x, at.y + size}, {at.x + size, at.y + size + ImGui::GetTextLineHeight() + 4 * s}, true);
      dl->AddText({at.x + 1, at.y + size + 2 * s}, ImGui::GetColorU32(ImGuiCol_Text), m.name.c_str());
      ImGui::PopClipRect();
    }
    hint(doc_.selection().empty() ? "Click to add it to the document, or drag it onto an object" : "Click to give it to the selected objects, or drag it onto any object");
    if (hit) {
      current_ = ensureMaterial(doc_, m.name);
      if (!doc_.selection().empty()) assign(current_);
      host_.openPanel();
    }
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
      ImGui::SetDragDropPayload("AK_LIBRARY", m.name.c_str(), m.name.size() + 1);
      ImVec2 c = ImGui::GetCursorScreenPos();
      ImGui::Dummy({48 * s, 48 * s});
      drawPicture(ImGui::GetWindowDrawList(), doc_, libraryPtr(m), c, 48 * s);
      ImGui::TextUnformatted(m.name.c_str());
      ImGui::EndDragDropSource();
    }
    ImGui::EndGroup();
    ImGui::PopID();
  }
  if (!k) ImGui::TextDisabled(f.empty() && libraryGroup_.empty() ? "Nothing here yet. Right-click a material in the panel: Add to my library" : "Nothing by that name");
  ImGui::EndChild();
  ImGui::End();
}

void MaterialsPanel::readMine() {
  mineRead_ = true, mineFiles_.clear();
  mine_.editMaterials("Clear", [](Document::State& st) { st.materials.clear(), st.pictures.clear(); });
  std::error_code ec;
  std::vector<std::filesystem::path> files;
  for (auto& e : std::filesystem::directory_iterator(mineFolder(), ec))
    if (lower(utf8Of(e.path().extension())) == ".akm") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  for (auto& f : files) guard([&] { mineFiles_.push_back({addMaterial(mine_, loadMaterialFile(mine_, utf8Of(f))), utf8Of(f)}); });
}

bool MaterialsPanel::dropPicture(const std::string& path) {
  const auto dot = path.find_last_of('.');
  const auto& known = pictures::extensions();
  if (dot == std::string::npos || std::find(known.begin(), known.end(), lower(path.substr(dot + 1))) == known.end()) return false;
  dropped_ = path, droppedFor_ = 0;
  return true;
}

void MaterialsPanel::windows() {
  // Dropped beside every view: laid in the model as a picture of its own.
  if (!dropped_.empty() && ++droppedFor_ > 30) host_.run("Picture \"" + std::exchange(dropped_, {}) + "\"");
  if (libraryOpen_) library();
  uv_.draw();
}

void MaterialsPanel::dropOnView(const std::function<render::PickHit()>& pick) {
  if (!dropped_.empty() && ImGui::IsItemHovered()) {
    // Rhino does the same: a picture dropped on an object becomes a material that shows it.
    const std::string file = std::exchange(dropped_, {});
    const auto hit = pick();
    if (!hit) return host_.run("Picture \"" + file + "\"");
    return guard([&] {
      Transaction tx(doc_, "Picture on an object");
      RenderMaterial m = newMaterial("Picture");
      auto& t = m.slot(TexSlot::Color);
      t.pattern = TexturePattern::Image, t.image = keepPicture(doc_, file), t.projection = TexProjection::Channel, t.realSize = false, t.useAlpha = true;
      m.name = t.image.substr(0, t.image.find_last_of('.'));
      current_ = addMaterial(doc_, m);
      assignMaterial(doc_, {hit.id}, current_);
      host_.showRendered();
      host_.print("Material " + documentMaterial(doc_, current_)->name + " on 1 object, once over each surface or its mapping");
    });
  }
  if (!ImGui::BeginDragDropTarget()) return;
  std::string id;
  if (auto* p = ImGui::AcceptDragDropPayload("AK_MATERIAL")) id = static_cast<const char*>(p->Data);
  if (auto* p = ImGui::AcceptDragDropPayload("AK_LIBRARY")) id = ensureMaterial(doc_, static_cast<const char*>(p->Data));
  ImGui::EndDragDropTarget();
  if (id.empty()) return;
  current_ = id;
  auto hit = pick();
  if (!hit) return host_.print("No object there");
  // On a selected object: all that are selected. With Ctrl: only the face under the mouse.
  std::vector<ObjectId> ids{hit.id};
  if (ImGui::GetIO().KeyCtrl && hit.face > 0) ids = {faceRef(hit.id, hit.face)};
  else if (doc_.selection().count(hit.id)) ids.assign(doc_.selection().begin(), doc_.selection().end());
  assignMaterial(doc_, ids, id);
  host_.showRendered();
  host_.print("Material " + documentMaterial(doc_, id)->name + (ids[0] == hit.id ? " on " + std::to_string(ids.size()) + " object(s)" : " on one face"));
}

// ---- Properties: the Material and Texture mapping pages ------------------------------------------------

namespace {
// Objects of the selection that have faces, which is what materials and mappings are for.
std::vector<ObjectId> withFaces(const Document& doc, const std::vector<ObjectId>& ids) {
  std::vector<ObjectId> out;
  for (auto id : ids)
    if (auto o = doc.get(id); o && o->mapping) out.push_back(id);
  return out;
}
}  // namespace

// A drag on a slider or a colour is one step for Undo; it ends in newFrame.
void MaterialsPanel::change(const char* what, const std::function<void()>& f) {
  guard([&] {
    if (!editing_ && ImGui::IsAnyItemActive() && !doc_.inTransaction()) doc_.begin(what), editing_ = true;
    f();
  });
}

void MaterialsPanel::materialPage(const std::vector<ObjectId>& picked, const std::vector<ObjectId>& faces) {
  const auto ids = withFaces(doc_, picked);
  if (ids.empty() && faces.empty()) {
    ImGui::TextWrapped("Nothing here takes a material. Pick a surface, a solid or a mesh.");
    return;
  }
  if (!faces.empty() && props::section("Picked faces")) {
    if (props::begin("faces")) {
      props::say("Faces", std::to_string(faces.size()).c_str());
      // The material they all have of their own, if it is one and the same.
      std::string id;
      bool one = true, any = false;
      for (auto r : faces) {
        std::string mine;
        if (auto o = doc_.get(refObject(r)); o && refFace(r) >= 1 && std::size_t(refFace(r)) <= o->names.faces.size())
          if (auto it = o->faceMaterials.find(o->names.faces[std::size_t(refFace(r) - 1)]); it != o->faceMaterials.end()) mine = it->second;
        one = one && (!any || mine == id);
        id = mine, any = true;
      }
      if (!one) id.clear();
      props::row("Material");
      if (materialCombo("##facemat", doc_, id, one ? "As the object" : "Varies")) {
        guard([&] { assignMaterial(doc_, faces, id); });
        host_.showRendered();
      }
      props::row("");
      if (ImGui::Button("Same as the rest")) guard([&] { assignMaterial(doc_, faces, ""); });
      props::end();
    }
  }
  if (ids.empty()) return;
  const auto first = doc_.get(ids[0]);
  bool same = true, sameLayer = true, own = false, byLayer = false;
  for (auto i : ids) {
    const auto o = doc_.get(i);
    same = same && o->material == first->material;
    sameLayer = sameLayer && o->layer == first->layer;
    (o->material.empty() ? byLayer : own) = true;
  }
  const Layer* l = doc_.layer(first->layer);
  const auto layers = l ? documentMaterial(doc_, l->material) : nullptr;
  MaterialPtr shown = same && (!first->material.empty() || sameLayer) ? materialOf(doc_, *first) : nullptr;
  if (props::section("Material") && props::begin("material")) {
    props::row("Taken from");
    bool parent = true;
    for (auto i : ids) parent = parent && doc_.get(i)->material == kMaterialByParent;
    const char* from = own && byLayer ? "Varies" : parent ? "The block it is part of" : own ? "The object" : "Its layer";
    if (ImGui::BeginCombo("##from", from)) {
      if (ImGui::Selectable("Its layer", byLayer && !own)) guard([&] { assignMaterial(doc_, ids, ""); });
      if (ImGui::Selectable("The block it is part of", parent)) guard([&] { assignMaterial(doc_, ids, kMaterialByParent); });
      hint("For parts of a block: each use of the block gives them its own material");
      if (ImGui::Selectable("The object", own && !byLayer && !parent)) guard([&] {
          // Each keeps what it shows now, as its own.
          Transaction t(doc_, "Material by object");
          for (auto i : ids) {
            const auto o = doc_.get(i);
            if (!o->material.empty() && o->material != kMaterialByParent) continue;
            const auto m = materialOf(doc_, *o);
            assignMaterial(doc_, {i}, m && documentMaterial(doc_, m->id) ? m->id : ensureMaterial(doc_, m ? m->name : "White plaster"));
          }
        });
      ImGui::EndCombo();
    }
    props::row("Material");
    std::string id = same ? first->material : std::string();
    if (id == kMaterialByParent) id.clear();
    std::string none = parent ? "By the block" : layers ? "By layer: " + layers->name : "(display colour)";
    if (!same) none = "Varies";
    if (materialCombo("##material", doc_, id, none.c_str())) {
      guard([&] { assignMaterial(doc_, ids, id); });
      host_.showRendered();
    }
    props::row("");
    ImGui::BeginDisabled(!shown);
    if (ImGui::Button("Edit...")) {
      current_ = documentMaterial(doc_, shown->id) ? shown->id : ensureMaterial(doc_, shown->name);
      host_.openPanel();
    }
    hint("Every setting and picture of it, in the Materials panel");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("New...")) guard([&] {
        Transaction t(doc_, "New material");
        const std::string fresh = addMaterial(doc_, newMaterial("Custom"));
        assignMaterial(doc_, ids, fresh);
        current_ = fresh;
        host_.showRendered();
      });
    props::end();
  }
  // What it looks like, and the values changed most, right here.
  if (shown && documentMaterial(doc_, shown->id)) {
    if (props::section("Preview")) preview(*shown);
    if (props::section("Look")) {
      const int uses = materialUses(doc_, shown->id);
      if (uses > int(ids.size())) ImGui::TextDisabled("Changes all %d objects that use it", uses);
      if (props::begin("look")) {
        RenderMaterial m = *shown;
        bool ch = false;
        props::row("Name");
        static std::string name;
        static std::string of;
        static bool typing = false;
        if (!typing || of != m.id) name = m.name, of = m.id;
        ImGui::InputText("##mname", &name);
        typing = ImGui::IsItemActive();
        if (ImGui::IsItemDeactivatedAfterEdit() && of == m.id && name != m.name && !name.empty()) m.name = freeMaterialName(doc_, name), ch = true;
        props::row("Colour");
        ch |= colorEdit("##base", m.base);
        float gloss = 1 - m.roughness;
        props::row("Gloss");
        if (percent("##gloss", gloss)) m.roughness = 1 - gloss, ch = true;
        props::row("Metallic");
        ch |= percent("##metal", m.metallic);
        props::row("Reflectivity");
        ch |= percent("##refl", m.reflectivity);
        props::row("Transparency");
        ch |= percent("##clear", m.opacity, true);
        if (m.opacity < 0.99f) {
          props::row("Bends light (IOR)");
          ch |= ImGui::SliderFloat("##ior", &m.ior, 1.f, 2.5f, "%.2f");
        }
        props::row("Lacquer");
        ch |= percent("##coat", m.clearcoat);
        props::end();
        if (ch) change("Edit material", [&] {
            doc_.editMaterials("Edit material", [&](Document::State& st) {
              for (auto& x : st.materials)
                if (x->id == m.id) x = std::make_shared<const RenderMaterial>(m);
            });
          });
      }
    }
  }
  if (props::section("Decals")) decals(ids);
  if (ids.size() == 1 && !doc_.get(ids[0])->faceMaterials.empty() && props::section("Faces with their own")) {
    const auto o = doc_.get(ids[0]);
    if (props::begin("own")) {
      for (auto& [face, mid] : o->faceMaterials) {
        ImGui::PushID(face.c_str());
        const auto at = std::find(o->names.faces.begin(), o->names.faces.end(), face);
        const std::string label = at == o->names.faces.end() ? face : "Face " + std::to_string(at - o->names.faces.begin() + 1);
        props::row(label.c_str());
        std::string now = mid;
        ImGui::SetNextItemWidth(-28 * px());
        if (materialCombo("##m", doc_, now, "(as the object)") && at != o->names.faces.end())
          guard([&] { assignMaterial(doc_, {faceRef(ids[0], int(at - o->names.faces.begin()) + 1)}, now); });
        ImGui::PopID();
      }
      props::end();
    }
    if (ImGui::Button("Remove them all")) host_.run("RemoveFaceMaterials");
  }
  ImGui::Spacing();
  ImGui::TextDisabled("Ctrl+Shift+click picks a single face.");
}

// Pictures stuck on the objects. The list is the first one's; a change goes to the same number of each.
void MaterialsPanel::decals(const std::vector<ObjectId>& ids) {
  if (ImGui::Button("Add...")) ImGui::OpenPopup("decal kinds");
  if (ImGui::BeginPopup("decal kinds")) {
    for (auto [label, kind] : {std::pair{"Flat, by three corners", "Planar"}, std::pair{"Round a cylinder", "Cylindrical"}, std::pair{"On a ball", "Spherical"}, std::pair{"Over each surface", "UV"}})
      if (ImGui::Selectable(label))
        if (std::string p = openFileDialog("Picture to stick on", kPictures); !p.empty()) host_.run("ApplyDecal \"" + p + "\" " + kind + (std::strcmp(kind, "UV") ? "" : " 0% Both"));
    ImGui::EndPopup();
  }
  hint("A label, a sign or a logo on top of the material, without a place in the material itself");
  const auto o = doc_.get(ids[0]);
  if (!o->decals) return;
  const auto all = *o->decals;
  auto apply = [&](std::size_t at, const std::function<void(std::vector<Decal>&)>& f) {
    change("Edit decal", [&] {
      Transaction t(doc_, "Edit decal");
      for (auto i : ids)
        if (auto q = doc_.get(i); q->decals && at < q->decals->size()) {
          auto n = *q->decals;
          f(n);
          mapping::setDecals(doc_, i, std::move(n));
        }
    });
  };
  if (!props::begin("decals")) return;
  for (std::size_t k = all.size(); k-- > 0;) {   // the uppermost first
    const Decal& d = all[k];
    ImGui::PushID(int(k));
    props::row(d.place.type == MappingType::Planar ? "Flat" : d.place.type == MappingType::Surface ? "Over the surface" : d.place.type == MappingType::Spherical ? "On a ball" : "Round a cylinder");
    bool on = d.on;
    if (ImGui::Checkbox("##on", &on)) apply(k, [&](auto& v) { v[k].on = on; });
    ImGui::SameLine();
    ImGui::TextUnformatted(d.image.c_str());
    props::row("");
    if (ImGui::SmallButton("Up") && k + 1 < all.size()) apply(k, [&](auto& v) { if (k + 1 < v.size()) std::swap(v[k], v[k + 1]); });
    ImGui::SameLine();
    if (ImGui::SmallButton("Down") && k > 0) apply(k, [&](auto& v) { std::swap(v[k], v[k - 1]); });
    ImGui::SameLine();
    if (ImGui::SmallButton("Picture..."))
      if (std::string p = openFileDialog("Picture to stick on", kPictures); !p.empty())
        guard([&] {
          Transaction t(doc_, "Decal picture");
          const std::string name = keepPicture(doc_, p);
          apply(k, [&](auto& v) { v[k].image = name; });
        });
    ImGui::SameLine();
    if (ImGui::SmallButton("Remove")) apply(k, [&](auto& v) { v.erase(v.begin() + std::ptrdiff_t(k)); });
    props::row("Transparency");
    float t = float(d.transparency);
    if (percent("##t", t)) apply(k, [&](auto& v) { v[k].transparency = t; });
    if (d.place.type != MappingType::Surface) {
      props::row("Shown on faces");
      const char* sides[] = {"Turned to it", "Turned away", "Both"};
      int side = int(d.side);
      if (ImGui::Combo("##side", &side, sides, 3)) apply(k, [&](auto& v) { v[k].side = Decal::Side(side); });
      if (d.place.type != MappingType::Planar) {
        props::row("From, to (degrees)");
        float a[2] = {float(d.from), float(d.to)};
        if (ImGui::DragFloat2("##sweep", a, 0.5f, -360, 720, "%.1f")) apply(k, [&](auto& v) { v[k].from = a[0], v[k].to = a[1]; });
        if (d.place.type == MappingType::Spherical) {
          props::row("Low, high (degrees)");
          float b[2] = {float(d.low), float(d.high)};
          if (ImGui::DragFloat2("##height", b, 0.5f, -90, 90, "%.1f")) apply(k, [&](auto& v) { v[k].low = b[0], v[k].high = b[1]; });
        }
      }
      props::row("Centre X Y Z");
      const Vec3 c = d.place.frame.origin;
      float at[3] = {float(c.x), float(c.y), float(c.z)};
      if (ImGui::DragFloat3("##centre", at, 1, 0, 0, "%.5g")) apply(k, [&](auto& v) { v[k].place.frame.origin = {at[0], at[1], at[2]}; });
      props::row(d.place.type == MappingType::Planar ? "Width, height" : "Across, height");
      float z[2] = {float(d.place.size.x), float(d.place.type == MappingType::Planar ? d.place.size.y : std::abs(d.place.size.z))};
      if (ImGui::DragFloat2("##size", z, 1, 1e-4f, 1e7f, "%.5g", ImGuiSliderFlags_AlwaysClamp))
        apply(k, [&](auto& v) {
          Vec3& q = v[k].place.size;
          q.x = z[0];
          if (v[k].place.type == MappingType::Planar) q.y = z[1];
          else q.y = z[0], q.z = std::copysign(v[k].place.type == MappingType::Spherical ? z[0] : z[1], q.z);
        });
    }
    ImGui::PopID();
  }
  props::end();
}

void MaterialsPanel::mappingPage(const std::vector<ObjectId>& picked) {
  const auto ids = withFaces(doc_, picked);
  if (ids.empty()) {
    ImGui::TextWrapped("Nothing here takes a texture mapping. Pick a surface, a solid or a mesh.");
    return;
  }
  const auto first = doc_.get(ids[0]);
  // The channels any of them has.
  std::set<int> numbers{channel_};
  for (auto i : ids)
    for (auto& c : doc_.get(i)->mapping->channels) numbers.insert(c.channel);

  if (props::section("Channels")) {
    if (ImGui::BeginTable("channels", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Channel", ImGuiTableColumnFlags_WidthStretch, 0.3f);
      ImGui::TableSetupColumn("Mapping", ImGuiTableColumnFlags_WidthStretch, 0.7f);
      ImGui::TableHeadersRow();
      for (int n : numbers) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::Selectable(std::to_string(n).c_str(), n == channel_, ImGuiSelectableFlags_SpanAllColumns)) channel_ = n;
        ImGui::TableNextColumn();
        const TextureMapping* m = first->mapping->channel(n);
        bool same = true;
        for (auto i : ids) {
          const auto* k = doc_.get(i)->mapping->channel(n);
          same = same && (k ? k->type : MappingType{}) == (m ? m->type : MappingType{});
        }
        ImGui::TextUnformatted(!same ? "Varies" : m ? mappingTypeName(m->type) : "(the surface's own)");
      }
      ImGui::EndTable();
    }
    const std::string n = std::to_string(channel_);
    if (ImGui::Button("Add or change")) ImGui::OpenPopup("mapping kinds");
    ImGui::SameLine();
    bool any = false;
    for (auto i : ids) any = any || doc_.get(i)->mapping->channel(channel_);
    ImGui::BeginDisabled(!any);
    if (ImGui::Button("Remove")) host_.run("RemoveMappingChannel " + n);
    ImGui::EndDisabled();
    ImGui::SameLine();
    int next = *numbers.rbegin() + 1;
    const bool more = ImGui::Button(" + ");
    hint("A new channel: another mapping beside these, for a texture that asks for it");
    if (more) channel_ = std::min(next, 99999), ImGui::OpenPopup("mapping kinds");
    if (ImGui::BeginPopup("mapping kinds")) {
      auto run = [&](const std::string& c) { host_.run(c); };
      if (ImGui::Selectable("Planar")) run("ApplyPlanarMapping Object UV " + n);
      if (ImGui::Selectable("Box")) run("ApplyBoxMapping Object Yes " + n);
      if (ImGui::Selectable("Cylindrical")) run("ApplyCylindricalMapping Object Yes " + n);
      if (ImGui::Selectable("Spherical")) run("ApplySphericalMapping Object " + n);
      if (ImGui::Selectable("Surface")) run("ApplySurfaceMapping " + n);
      if (ImGui::Selectable("Unwrapped")) run("Unwrap enter AsRigidAsPossible " + n + " enter enter enter");
      if (ImGui::Selectable("From another surface...")) run("ApplyCustomMapping");
      if (ImGui::Selectable("Same as another object...")) run("MatchMapping");
      ImGui::EndPopup();
    }
  }

  // The settings of this channel. What differs between the objects says so; a change goes to all of them.
  std::vector<std::pair<ObjectId, TextureMapping>> have;
  for (auto i : ids)
    if (const auto* m = doc_.get(i)->mapping->channel(channel_)) have.push_back({i, *m});
  if (!have.empty()) {
    const TextureMapping k = have[0].second;
    auto apply = [&](const std::function<void(TextureMapping&)>& f) {
      change("Edit mapping", [&] {
        Transaction t(doc_, "Edit mapping");
        for (auto& [i, m] : have) {
          TextureMapping n = *doc_.get(i)->mapping->channel(channel_);
          f(n);
          mapping::setChannel(doc_, i, n);
        }
      });
    };
    // Three boxes, one for each of x, y and z; only the one changed is given to the others.
    auto three = [&](const char* label, const std::function<Vec3(const TextureMapping&)>& get, const std::function<void(TextureMapping&, int, double)>& set,
                     float speed, const char* fmt) {
      props::row(label);
      ImGui::PushID(label);
      const Vec3 v = get(k);
      const float w = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemInnerSpacing.x) / 3;
      for (int a = 0; a < 3; ++a) {
        auto part = [a](const Vec3& p) { return a == 0 ? p.x : a == 1 ? p.y : p.z; };
        bool same = true;
        for (auto& h : have) same = same && std::abs(part(get(h.second)) - part(v)) < 1e-9;
        double d = part(v);
        if (a) ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::SetNextItemWidth(w);
        ImGui::PushID(a);
        if (ImGui::DragScalar("##v", ImGuiDataType_Double, &d, speed, nullptr, nullptr, same ? fmt : "varies"))
          apply([&](TextureMapping& m) { set(m, a, d); });
        ImGui::PopID();
      }
      ImGui::PopID();
    };
    auto member = [](Vec3& p, int a) -> double& { return a == 0 ? p.x : a == 1 ? p.y : p.z; };
    const bool shape = k.type == MappingType::Planar || k.type == MappingType::Box || k.type == MappingType::Cylindrical || k.type == MappingType::Spherical;
    if (shape && props::section("Mapping shape") && props::begin("shape")) {
      three("Size X Y Z", [](const TextureMapping& m) { return m.size; },
            [&](TextureMapping& m, int a, double d) { member(m.size, a) = std::copysign(std::max(std::abs(d), 0.001), member(m.size, a)); }, 1, "%.5g");
      three("Centre X Y Z", [](const TextureMapping& m) { return m.frame.origin; },
            [&](TextureMapping& m, int a, double d) { member(m.frame.origin, a) = d; }, 1, "%.5g");
      three("Turned X Y Z", [](const TextureMapping& m) { return anglesOf(m.frame.xAxis, m.frame.yAxis); },
            [&](TextureMapping& m, int a, double d) {
              Vec3 e = anglesOf(m.frame.xAxis, m.frame.yAxis);
              member(e, a) = d;
              axesOf(e, m.frame.xAxis, m.frame.yAxis);
            }, 0.5f, "%.5g\xC2\xB0");
      if (k.type == MappingType::Box || k.type == MappingType::Cylindrical) {
        props::row("Capped");
        bool on = k.capped;
        if (ImGui::Checkbox("##capped", &on)) apply([&](TextureMapping& m) { m.capped = on; });
      }
      if (k.type == MappingType::Box || k.type == MappingType::Cylindrical) {
        props::row("Sides");
        if (ImGui::BeginCombo("##sides", k.divided ? "Own part each" : "Same on each")) {
          if (ImGui::Selectable("The whole picture on each side", !k.divided)) apply([](TextureMapping& m) { m.divided = false; });
          if (ImGui::Selectable("Each side its own part of it", k.divided)) apply([](TextureMapping& m) { m.divided = true; });
          ImGui::EndCombo();
        }
      }
      props::row("Projection");
      if (ImGui::BeginCombo("##ray", k.ray ? "Along the surface" : "Closest point")) {
        if (ImGui::Selectable("To the closest point", !k.ray)) apply([](TextureMapping& m) { m.ray = false; });
        if (ImGui::Selectable("Along the surface", k.ray)) apply([](TextureMapping& m) { m.ray = true; });
        ImGui::EndCombo();
      }
      props::row("");
      if (ImGui::SmallButton("Fit again")) host_.run("EditMapping " + std::to_string(channel_) + " Fit");
      ImGui::SameLine();
      if (ImGui::SmallButton("Equal")) host_.run("EditMapping " + std::to_string(channel_) + " EqualSize");
      hint("The same size all ways");
      ImGui::SameLine();
      if (ImGui::SmallButton("Picture's shape")) host_.run("EditMapping " + std::to_string(channel_) + " PictureShape");
      hint("In the proportions of the picture that the material shows by this channel");
      if (k.type == MappingType::Planar) {
        props::row("Keep depth (UVW)");
        bool on = k.uvw;
        if (ImGui::Checkbox("##uvw", &on)) apply([&](TextureMapping& m) { m.uvw = on; });
      }
      props::end();
    }
    if (props::section("Picture placement") && props::begin("uvw")) {
      three("Repeat U V W", [](const TextureMapping& m) { return m.repeat; }, [&](TextureMapping& m, int a, double d) { member(m.repeat, a) = d; }, 0.02f, "%.4g");
      three("Offset U V W", [](const TextureMapping& m) { return m.offset; }, [&](TextureMapping& m, int a, double d) { member(m.offset, a) = d; }, 0.005f, "%.4g");
      three("Rotation U V W", [](const TextureMapping& m) { return m.rotation; }, [&](TextureMapping& m, int a, double d) { member(m.rotation, a) = d; }, 0.5f, "%.4g\xC2\xB0");
      props::end();
    }
    if (ids.size() == 1 && shape && ImGui::Button("Show handles")) host_.run("MappingWidget " + std::to_string(channel_));
    if (ids.size() == 1 && k.type == MappingType::Unwrap && ImGui::Button("UV editor")) host_.run("UVEditor");
  }
  if (props::section("Grain")) {
    if (ImGui::Button("Turn a quarter")) host_.run("GrainDirection Turn");
    hint("Turns wood grain and brushed metal a quarter round on the selected parts");
    ImGui::SameLine();
    if (ImGui::Button("Along the length")) host_.run("GrainDirection Length");
  }
  const auto mat = materialOf(doc_, *doc_.get(ids[0]));
  bool uses = false;
  if (mat)
    for (auto& t : mat->tex) uses = uses || (t.active() && t.projection != TexProjection::Flat && t.channel == channel_);
  if (mat && !have.empty() && !uses) {
    ImGui::TextWrapped("The material does not use this channel.");
    if (documentMaterial(doc_, mat->id) && ImGui::Button("Lay its textures by this channel")) {
      doc_.editMaterials("Use mapping channel", [&](Document::State& st) {
        for (auto& x : st.materials)
          if (x->id == mat->id) {
            RenderMaterial r = *x;
            for (auto& t : r.tex)
              if (t.used()) {
                t.channel = channel_;
                if (t.projection == TexProjection::Flat) t.projection = TexProjection::Box;
              }
            x = std::make_shared<const RenderMaterial>(r);
          }
      });
    }
  }
}

bool MaterialsPanel::command(const std::string& line) {
  const std::string c = lower(line.substr(0, line.find(' ')));
  if (c == "materials" || c == "rendermaterialeditor" || c == "materialeditor") {
    host_.openPanel();
    return true;
  }
  if (c == "mappingwidget") {
    std::vector<ObjectId> ids(doc_.selection().begin(), doc_.selection().end());
    int ch = std::atoi(line.substr(std::min(line.size(), c.size())).c_str());
    if (ch < 1) ch = channel_;
    if (ids.empty()) host_.print("Select objects first");
    else if (!handles_.show(ids, ch)) host_.print("None of them has a planar, box, cylindrical or spherical mapping on channel " + std::to_string(ch));
    else host_.print("Drag the arrows to move the mapping, the arcs to turn it, the squares to size it. MappingWidgetOff hides them.");
    return true;
  }
  if (c == "mappingwidgetoff") {
    handles_.hide();
    return true;
  }
  if (c == "uveditor") {
    uv_.open(doc_.selection().empty() ? kNoObject : *doc_.selection().begin(), channel_);
    return true;
  }
  if (c == "refreshalltextures") {
    refresh_();
    return false;   // the command itself says what changed
  }
  if (c == "materiallibrary" || c == "libraries") {
    libraryOpen_ = libraryFront_ = true;
    return true;
  }
  return false;
}

}  // namespace ak::app
