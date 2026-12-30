// The Sculpt screen's pickers, laid out as ZBrush has them: brush, stroke, alpha and material down
// the left of the view, the brush numbers along its top, a palette of brush pictures (B), the brush
// wall in the side panel, and the single-key sliders.
#include "app.hpp"

#include "file_dialog.hpp"
#include "icons3d.hpp"
#include "tool_text.hpp"
#include "sculpt_state.hpp"

#include <akriti/render/camera.hpp>

#include <stb_image.h>

#include <algorithm>
#include <cmath>

namespace ak::app {

using sculpt::Brush;
using sculpt::V3;

namespace {
constexpr int kPicture = 128;
const ImU32 kOrange = IM_COL32(235, 130, 30, 255);
// Two letters for each brush, as ZBrush has: B, then the letters.
const char* kCodes[] = {"ST", "CL", "CB", "MV", "SK", "IN", "PI", "CR", "DS", "FL", "HP", "TD", "LA", "NU", "SM", "MA", "PG",
                        "CS", "SC", "FI", "SP", "EM", "MT", "BL", "MG", "TW", "RX", "MO"};
static_assert(sizeof kCodes / sizeof *kCodes == std::size_t(Brush::Count));

// The slider handles are drawn faint so that the value written over them stays readable.
struct FaintGrab {
  FaintGrab() {
    ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab);
    c.w *= 0.35f;
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, c);
  }
  ~FaintGrab() { ImGui::PopStyleColor(); }
};

WGPUTextureView pictureOf(render::Gpu& gpu, std::map<int, std::unique_ptr<ScreenPicture>>& kept, int key, int size,
                          const std::function<std::vector<std::uint8_t>()>& make) {
  auto& p = kept[key];
  if (!p) {
    p = std::make_unique<ScreenPicture>();
    p->put(gpu, make(), size, size);
  }
  return p->view();
}

WGPUTextureView brushView(render::Gpu& gpu, SculptState& s, int b) {
  if (s.set.newScreen) return pictureOf(gpu, s.brushPictures, 1000 + b, 128, [&] { return sculpt::brushIcon(Brush(b), 128); });
  return pictureOf(gpu, s.brushPictures, b, kPicture, [&] { return sculpt::brushPicture(Brush(b), kPicture); });
}

WGPUTextureView alphaView(render::Gpu& gpu, SculptState& s, int i) {
  return pictureOf(gpu, s.alphaPictures, i, 64, [&] {
    std::vector<std::uint8_t> px(64 * 64 * 4, 255);
    const sculpt::Alpha* a = s.alphaAt(i);
    for (int y = 0; y < 64; ++y)
      for (int x = 0; x < 64; ++x) {
        const float g = a ? a->sample((float(x) + 0.5f) / 32 - 1, 1 - (float(y) + 0.5f) / 32) : 0;
        std::uint8_t* to = px.data() + (y * 64 + x) * 4;
        to[0] = to[1] = to[2] = std::uint8_t(28 + std::clamp(g, 0.0f, 1.0f) * 215);
      }
    return px;
  });
}

// A ball in a material, lit the way the view's shader lights it.
WGPUTextureView materialView(render::Gpu& gpu, SculptState& s, int c) {
  return pictureOf(gpu, s.materialPictures, c, 96, [&] {
    const render::ClayLook& look = render::clayLook(render::Clay(c));
    constexpr int n = 96;
    std::vector<std::uint8_t> px(n * n * 4, 0);
    const V3 key = V3{-0.45f, 0.6f, 0.66f}.normalized(), fill = V3{0.7f, -0.15f, 0.5f}.normalized(), half = (key + V3{0, 0, 1}).normalized();
    for (int y = 0; y < n; ++y)
      for (int x = 0; x < n; ++x) {
        V3 sum;
        int hits = 0;
        for (int k = 0; k < 4; ++k) {
          const float a = (float(x) + 0.25f + 0.5f * float(k & 1)) / (n / 2) - 1, b = 1 - (float(y) + 0.25f + 0.5f * float(k >> 1)) / (n / 2);
          const float r = a * a + b * b;
          if (r > 0.92f) continue;
          const V3 v = V3{a, b, std::sqrt(0.92f - r)}.normalized();
          V3 col{look.base[0], look.base[1], look.base[2]};
          if (look.mode == 2) col = v * 0.5f + V3{0.5f, 0.5f, 0.5f};
          if (look.mode == 0) {
            const float wrap = std::max(0.0f, (v.dot(key) + 0.35f) / 1.35f);
            col = col * (0.16f + 0.80f * wrap + 0.16f * std::max(0.0f, v.dot(fill)));
            col += V3{look.spec[0], look.spec[1], look.spec[2]} * std::pow(std::max(0.0f, v.dot(half)), look.sharp);
            col += V3{look.base[0], look.base[1], look.base[2]} * (0.25f * std::pow(1 - std::clamp(v.z, 0.0f, 1.0f), 3.0f));
            const float q = std::sin(std::floor(a * 30) * 12.9898f + std::floor(b * 30) * 78.233f) * 43758.5453f;
            col *= 1 + (q - std::floor(q) - 0.5f) * 2 * look.grain;
          }
          sum += col;
          ++hits;
        }
        if (!hits) continue;
        std::uint8_t* to = px.data() + (y * n + x) * 4;
        for (int k = 0; k < 3; ++k) to[k] = std::uint8_t(std::clamp(sum[k] / float(hits), 0.0f, 1.0f) * 255);
        to[3] = std::uint8_t(hits * 255 / 4);
      }
    return px;
  });
}

// A square button with a picture on it. `caption` is written under it, `corner` in its top corner.
bool pictureButton(const char* id, WGPUTextureView view, float side, bool chosen, const char* caption = nullptr, const char* corner = nullptr) {
  const float u = ImGui::GetFontSize() / 13.0f;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float text = caption ? ImGui::GetFontSize() + 2 * u : 0;
  const bool pressed = ImGui::InvisibleButton(id, {side, side + text});
  const bool hot = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, {p.x + side, p.y + side + text}, hot ? IM_COL32(72, 72, 78, 255) : IM_COL32(48, 48, 52, 255), 5 * u);
  if (view) dl->AddImageRounded(ImTextureRef(ImTextureID(view)), {p.x + 2 * u, p.y + 2 * u}, {p.x + side - 2 * u, p.y + side - 2 * u}, {0, 0}, {1, 1}, IM_COL32_WHITE, 4 * u);
  if (caption) {
    // Long names are written smaller, to fit their button.
    ImFont* font = ImGui::GetFont();
    float fs = ImGui::GetFontSize();
    ImVec2 t = ImGui::CalcTextSize(caption);
    if (t.x > side - 4 * u) fs *= (side - 4 * u) / t.x, t = font->CalcTextSizeA(fs, 1e6f, 0, caption);
    dl->AddText(font, fs, {p.x + (side - t.x) / 2, p.y + side - 1 * u + (ImGui::GetFontSize() - fs) / 2}, IM_COL32(232, 232, 235, 255), caption);
  }
  if (corner) dl->AddText({p.x + 5 * u, p.y + 3 * u}, IM_COL32(255, 205, 140, 255), corner);
  if (chosen) dl->AddRect(p, {p.x + side, p.y + side + text}, kOrange, 5 * u, 0, 2.5f * u);
  return pressed;
}

bool startsWith(const std::string& word, const std::string& with) {
  return with.size() <= word.size() && std::equal(with.begin(), with.end(), word.begin(), [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}
}  // namespace

// ---- pickers --------------------------------------------------------------------------------------

void App::sculptPalette(float width, const std::string& letters) {
  SculptState& s = sculptState();
  const float u = uiPx(), gap = 6 * u;
  // As many across as fit, at least three, filling the width.
  const int across = std::max(3, int((width + gap) / (96 * u + gap)));
  const float side = std::floor((width - float(across - 1) * gap) / float(across));
  int shown = 0;
  for (int b = 0; b < SculptSettings::kBrushes; ++b) {
    // Typed letters narrow the palette: the first letter of a name, or the two-letter code.
    if (!letters.empty() && !startsWith(kCodes[b], letters) && !(letters.size() == 1 && startsWith(sculpt::brushName(Brush(b)), letters))) continue;
    if (shown++ % across) ImGui::SameLine(0, gap);
    ImGui::PushID(b);
    if (pictureButton("brush", brushView(gpu_, s, b), side, s.set.brush == Brush(b), sculpt::brushName(Brush(b)), kCodes[b])) {
      s.set.brush = Brush(b);
      ImGui::CloseCurrentPopup();  // does nothing on the brush wall
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", sculpt::brushHelp(Brush(b)));
    ImGui::PopID();
  }
}

void App::sculptAlphaGrid(float width) {
  SculptState& s = sculptState();
  const float u = uiPx(), side = 52 * u, gap = 5 * u;
  const int b = int(s.set.brush);
  const int across = std::max(1, int((width + gap) / (side + gap)));
  for (int i = -1; i < s.alphaCount(); ++i) {
    if ((i + 1) % across) ImGui::SameLine(0, gap);
    ImGui::PushID(i);
    const sculpt::Alpha* a = s.alphaAt(i);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (pictureButton("alpha", alphaView(gpu_, s, i), side, s.set.alpha[b] == i)) s.set.pickAlpha(i);
    if (!a) ImGui::GetWindowDrawList()->AddText({p.x + 16 * u, p.y + side / 2 - ImGui::GetFontSize() / 2}, IM_COL32(210, 210, 210, 255), "Off");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", a ? a->name.c_str() : "No alpha");
    ImGui::PopID();
  }
  if (ImGui::Checkbox("One alpha for every brush", &s.set.oneAlpha) && s.set.oneAlpha) s.set.pickAlpha(s.set.alpha[b]);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Off: each brush keeps an alpha of its own");
  if (ImGui::Button("Import a picture as alpha...")) {
    const std::string path = openFileDialog("Alpha picture", {{"Pictures", {"png", "jpg", "jpeg", "bmp", "tga", "psd"}}});
    if (!path.empty()) {
      int w = 0, h = 0, n = 0;
      if (unsigned char* grey = stbi_load(path.c_str(), &w, &h, &n, 1)) {
        const auto slash = path.find_last_of("/\\");
        s.loaded.push_back(sculpt::alphaFromGrey(path.substr(slash == std::string::npos ? 0 : slash + 1), w, h, grey));
        stbi_image_free(grey);
        s.set.pickAlpha(s.alphaCount() - 1);
      } else {
        print("That picture could not be read");
      }
    }
  }
}

void App::sculptMaterialGrid(float width) {
  SculptState& s = sculptState();
  const float u = uiPx(), side = 62 * u, gap = 5 * u;
  const int across = std::max(1, int((width + gap) / (side + gap)));
  for (int c = 0; c < int(render::Clay::Count); ++c) {
    if (c % across) ImGui::SameLine(0, gap);
    ImGui::PushID(c);
    if (pictureButton("material", materialView(gpu_, s, c), side, int(s.set.clay) == c)) s.set.clay = render::Clay(c);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", render::clayName(render::Clay(c)));
    ImGui::PopID();
  }
}

void App::sculptStrokeOptions() {
  SculptState& s = sculptState();
  SculptSettings& set = s.set;
  const int k = int(set.stroke);
  if (ImGui::RadioButton("Dots", k == 0)) set.stroke = StrokeKind::Dots;
  ImGui::SameLine();
  if (ImGui::RadioButton("DragRect", k == 1)) set.stroke = StrokeKind::DragRect;
  ImGui::SameLine();
  if (ImGui::RadioButton("Spray", k == 2)) set.stroke = StrokeKind::Spray;
  const float width = std::max(220 * uiPx(), ImGui::GetContentRegionAvail().x);
  FaintGrab faint;
  float spacing = set.spacing * 100;
  ImGui::SetNextItemWidth(width);
  if (ImGui::SliderFloat("##spacing", &spacing, 2, 100, "Spacing %.0f %%")) set.spacing = spacing / 100;
  ImGui::Checkbox("LazyMouse (steady strokes)", &set.lazy);
  if (set.lazy) {
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##lazy", &set.lazyRadius, 2, 100, "Lazy radius %.0f");
  }
  ImGui::Checkbox("Alpha follows the stroke", &set.turnAlpha);
  ImGui::Checkbox("Turn each stamp by chance", &set.spin);
}

// The brush wall: every brush, alpha and material, always in sight.
void App::brushesPanel() {
  SculptState& s = sculptState();
  const float width = ImGui::GetContentRegionAvail().x;
  if (ImGui::CollapsingHeader("Brushes", ImGuiTreeNodeFlags_DefaultOpen)) {
    sculptPalette(width);
  }
  if (ImGui::CollapsingHeader("Alphas")) sculptAlphaGrid(width);
  if (ImGui::CollapsingHeader("Materials")) sculptMaterialGrid(width);
  if (!s.active()) ImGui::TextWrapped("Select a mesh and press Sculpt to use them.");
  ImGui::Dummy({1, 8 * uiPx()});
}

// ---- over the view ---------------------------------------------------------------------------------

void App::sculptFrameView(ViewPanel& v) {
  if (!sculpting() || v.locked || v.size.y < 1) return;
  SculptState& s = *sculpt_;
  const sculpt::Box3 b = s.session->box();
  if (!b.valid()) return;
  BBox box;
  box.add(s.origin + Vec3{b.lo.x, b.lo.y, b.lo.z});
  box.add(s.origin + Vec3{b.hi.x, b.hi.y, b.hi.z});
  saveView(v);
  v.cam.zoomExtents(box, double(v.size.x) / double(v.size.y));
}

void App::sculptTray(ViewPanel& v, ImVec2 p0, ImVec2 size) {
  SculptState& s = *sculpt_;
  SculptSettings& set = s.set;
  const float u = uiPx();
  const int b = int(set.brush);
  ImGui::PushID("tray");
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {5 * u, 5 * u});

  if (!set.newScreen) {
  // Down the left: what is being painted with.
  const float side = std::min(62 * u, (size.y - 110 * u) / 5);
  float y = p0.y + 36 * u;
  auto slot = [&](const char* id, WGPUTextureView view, const char* caption, const char* tip, const char* popup, float width, const std::function<void()>& body) {
    ImGui::SetCursorScreenPos({p0.x + 6 * u, y});
    if (pictureButton(id, view, side, false, caption)) ImGui::OpenPopup(popup);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
    ImGui::SetNextWindowPos({p0.x + 12 * u + side, y});
    y += side + ImGui::GetFontSize() + 7 * u;
    if (!body) return;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImGui::GetStyle().ItemSpacing);
    if (ImGui::BeginPopup(popup)) {
      ImGui::Dummy({width, 0});
      body();
      ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
  };
  ImGui::SetCursorScreenPos({p0.x + 6 * u, y});
  if (pictureButton("brush", brushView(gpu_, s, b), side, false, sculpt::brushName(set.brush))) s.palette = true, s.quickAt = {p0.x + 12 * u + side, y};
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Brush (B). Shift: smooth, Ctrl: mask, Alt: subtract.");
  y += side + ImGui::GetFontSize() + 7 * u;
  static const char* strokes[] = {"Dots", "DragRect", "Spray"};
  slot("stroke", nullptr, strokes[int(set.stroke)], "Stroke", "stroke", 260 * u, [&] { sculptStrokeOptions(); });
  {
    // The stroke drawn on its own button: dots, a square pulled out, or a scatter.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 c{p0.x + 6 * u + side / 2, y - side - ImGui::GetFontSize() - 7 * u + side / 2};
    const ImU32 ink = IM_COL32(235, 235, 240, 255);
    if (set.stroke == StrokeKind::Dots)
      for (int i = -2; i <= 2; ++i) dl->AddCircleFilled({c.x + float(i) * side * 0.16f, c.y - std::sin(float(i) * 1.2f) * side * 0.14f}, side * 0.06f, ink);
    else if (set.stroke == StrokeKind::DragRect)
      dl->AddRect({c.x - side * 0.28f, c.y - side * 0.28f}, {c.x + side * 0.28f, c.y + side * 0.28f}, ink, 0, 0, 2 * u), dl->AddLine(c, {c.x + side * 0.28f, c.y + side * 0.28f}, ink, 2 * u);
    else
      for (int i = 0; i < 12; ++i) dl->AddCircleFilled({c.x + std::cos(float(i) * 2.4f) * side * 0.03f * float(i), c.y + std::sin(float(i) * 2.4f) * side * 0.03f * float(i)}, side * 0.04f, ink);
  }
  const sculpt::Alpha* alpha = s.alphaAt(set.alpha[b]);
  slot("alpha", alphaView(gpu_, s, set.alpha[b]), alpha ? "Alpha" : "Alpha off", "Alpha: the texture of the brush", "alpha", 290 * u, [&] { sculptAlphaGrid(290 * u); });
  slot("material", materialView(gpu_, s, int(set.clay)), "Material", "Material", "material", 330 * u, [&] { sculptMaterialGrid(330 * u); });
  ImGui::SetCursorScreenPos({p0.x + 6 * u, y});
  if (set.polyframe) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.10f, 1)), ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
  const bool wasWire = set.polyframe;
  if (ImGui::Button("PolyF", {side, 0})) set.polyframe = !set.polyframe;
  if (wasWire) ImGui::PopStyleColor(2);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Show the mesh's faces (Shift+F)");
  ImGui::SetCursorScreenPos({p0.x + 6 * u, y + ImGui::GetFrameHeight() + 4 * u});
  if (ImGui::Button("Frame", {side, 0})) sculptFrameView(v);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Fit the piece in the view (F)");

  }

  if (set.newScreen && named_ && sculptTab_) {  // all of it is in the ribbon
    ImGui::PopStyleVar();
    ImGui::PopID();
    return;
  }

  // Along the top: the brush numbers. Drag along a number to change it; double click to type it.
  const float left = p0.x + 128 * u, right = p0.x + size.x - 6 * u;
  ImVec2 at{left, p0.y + 6 * u};
  auto place = [&](float width) {
    if (at.x + width > right && at.x > left) at = {left, at.y + ImGui::GetFrameHeight() + 4 * u};
    ImGui::SetCursorScreenPos(at);
    at.x += width + 6 * u;
  };
  auto number = [&](const char* id, float* value, float speed, float lo, float hi, const char* format, const char* widest) {
    const float w = ImGui::CalcTextSize(widest).x + 14 * u;
    place(w);
    ImGui::SetNextItemWidth(w);
    return ImGui::DragFloat(id, value, speed, lo, hi, format, ImGuiSliderFlags_AlwaysClamp);
  };
  number("##size", &set.size, 1.0f, 1, 1000, "Draw Size %.0f", "Draw Size 1000");
  number("##focal", &set.focal[b], 0.6f, -100, 100, "Focal %.0f", "Focal -100");
  float z = set.intensity[b] * 100;
  if (number("##z", &z, 0.4f, 0, 100, "Intensity %.0f", "Intensity 100")) set.intensity[b] = z / 100;
  auto toggle = [&](const char* label, bool on, const char* tip) {
    place(ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2);
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.10f, 1)), ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    const bool pressed = ImGui::Button(label);
    if (on) ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
    return pressed;
  };
  if (toggle("ZAdd", !set.subtract, "Add (Alt while drawing subtracts)")) set.subtract = false;
  if (toggle("ZSub", set.subtract, "Subtract (Alt while drawing adds)")) set.subtract = true;
  if (toggle("X", set.symX, "Mirror across X (key X)")) set.symX = !set.symX;
  if (toggle("Y", set.symY, "Mirror across Y")) set.symY = !set.symY;
  if (toggle("Z", set.symZ, "Mirror across Z")) set.symZ = !set.symZ;
  if (toggle("Sculptris", set.dyntopo, "Sculptris Pro: triangles are added and removed under the brush")) set.dyntopo = !set.dyntopo;
  if (set.newScreen) {  // what today's screen has down the left of the view
    sculpt::BrushFeel& feel = set.feel[b];
    const float wide = ImGui::CalcTextSize("Constant").x + ImGui::GetFrameHeight() + 14 * u;
    place(wide);
    ImGui::SetNextItemWidth(wide);
    if (ImGui::BeginCombo("##falloff", sculpt::falloffName(feel.falloff))) {
      for (int f = 0; f < int(sculpt::Falloff::Count); ++f)
        if (ImGui::Selectable(sculpt::falloffName(sculpt::Falloff(f)), int(feel.falloff) == f)) feel.falloff = sculpt::Falloff(f);
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Falloff: how the brush fades to its rim");
    auto popup = [&](const char* label, const char* id, const char* tip, float width, const std::function<void()>& body) {
      if (toggle(label, false, tip)) ImGui::OpenPopup(id);
      ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImGui::GetStyle().ItemSpacing);
      if (ImGui::BeginPopup(id)) {
        ImGui::Dummy({width, 0});
        body();
        ImGui::EndPopup();
      }
      ImGui::PopStyleVar();
    };
    popup("Stroke", "stroke", "Dots, a stamp dragged out, or spray", 260 * u, [&] { sculptStrokeOptions(); });
    popup("Alpha", "alpha", "The texture of the brush", 290 * u, [&] { sculptAlphaGrid(290 * u); });
    popup("Material", "material", "How the clay looks", 330 * u, [&] { sculptMaterialGrid(330 * u); });
    if (toggle("PolyF", set.polyframe, "Show the mesh's faces (Shift+W)")) set.polyframe = !set.polyframe;
    if (toggle("Frame", false, "Fit the piece in the view (the keypad's dot)")) sculptFrameView(v);
    if (toggle("Gizmo", s.gizmo, "Arrows, rings and boxes that move what is not masked")) s.gizmo = !s.gizmo, s.gizmoSeen = std::size_t(-1);
  }
  const bool done = toggle("Done", false, "Keep the sculpted mesh");
  ImGui::PopStyleVar();
  ImGui::PopID();
  if (done) sculptLeave(true);
}

// ---- the new screen's tool column: one button for each family of brushes -----------------------------

float App::sculptColumnWidth() const {
  if (!sculpting() || !sculpt_->set.newScreen) return 0;
  return (sculpt_->set.toolColumns == 2 ? 146.0f : 56.0f) * uiPx();
}

void App::sculptColumn(ImVec2 pos, ImVec2 size) {
  SculptState& s = *sculpt_;
  SculptSettings& set = s.set;
  const float u = uiPx(), gap = 2 * u;
  const auto& families = sculpt::brushFamilies();
  const int across = set.toolColumns, rows = (int(families.size()) + across - 1) / across;
  // Two wide, the pictures are full size; all shrink before any would be left out.
  const float cellWide = (size.x - 8 * u - float(across - 1) * gap) / float(across);
  const float cell = std::floor(std::min({cellWide, (size.y - 8 * u) / float(rows) - gap, 68 * u}));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (std::size_t i = 0; i < families.size() && i < std::size(set.familyPick); ++i) {
    const auto& family = families[i];
    const int count = int(family.brushes.size());
    bool holds = false;
    for (int k = 0; k < count; ++k)
      if (family.brushes[std::size_t(k)] == set.brush) set.familyPick[i] = k, holds = true;
    const Brush shown = family.brushes[std::size_t(std::clamp(set.familyPick[i], 0, count - 1))];
    const ImVec2 at{pos.x + 4 * u + float(int(i) % across) * (cell + gap), pos.y + 4 * u + float(int(i) / across) * (cell + gap)};
    ImGui::PushID(int(i));
    ImGui::SetCursorScreenPos(at);
    const bool pressed = ImGui::InvisibleButton("family", {cell, cell}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hot = ImGui::IsItemHovered();
    if (holds || hot) dl->AddRectFilled(at, {at.x + cell, at.y + cell}, ImGui::GetColorU32(holds ? ImGuiCol_Header : ImGuiCol_ButtonHovered), 6 * u);
    dl->AddImage(reinterpret_cast<ImTextureID>(brushView(gpu_, s, int(shown))), {at.x + 2 * u, at.y + 2 * u}, {at.x + cell - 2 * u, at.y + cell - 2 * u});
    if (holds) dl->AddRect(at, {at.x + cell, at.y + cell}, IM_COL32(217, 115, 26, 255), 6 * u, 0, 2 * u);
    if (count > 1)  // the corner that says there are more
      dl->AddTriangleFilled({at.x + cell - 3 * u, at.y + cell - 10 * u}, {at.x + cell - 3 * u, at.y + cell - 3 * u}, {at.x + cell - 10 * u, at.y + cell - 3 * u},
                            ImGui::GetColorU32(ImGuiCol_Text));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
      ImGui::SetTooltip("%s\n%s%s", sculpt::brushName(shown), sculpt::brushHelp(shown), count > 1 ? "\nClick again, or right-click, for the others of its family" : "");
    if (pressed) {
      if (count > 1 && (holds || ImGui::IsMouseReleased(ImGuiMouseButton_Right))) ImGui::OpenPopup("others");
      set.brush = shown;
    }
    ImGui::SetNextWindowPos({pos.x + size.x + 2 * u, at.y});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * u, 6 * u});
    if (ImGui::BeginPopup("others")) {
      ImGui::TextDisabled("%s", family.name.c_str());
      for (int k = 0; k < count; ++k) {
        const Brush b = family.brushes[std::size_t(k)];
        ImGui::PushID(k);
        if (k) ImGui::SameLine(0, 6 * u);
        if (pictureButton("one", brushView(gpu_, s, int(b)), 72 * u, set.brush == b, sculpt::brushName(b))) set.brush = b, set.familyPick[i] = k, ImGui::CloseCurrentPopup();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", sculpt::brushHelp(b));
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
  }
  // Its right edge drags it one or two wide.
  ImGui::SetCursorScreenPos({pos.x + size.x - 5 * u, pos.y});
  ImGui::InvisibleButton("##wider", {5 * u, size.y});
  if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    dl->AddRectFilled({pos.x + size.x - 3 * u, pos.y}, {pos.x + size.x, pos.y + size.y}, ImGui::GetColorU32(ImGuiCol_SeparatorHovered));
  }
  if (ImGui::IsItemActive()) set.toolColumns = ImGui::GetIO().MousePos.x - pos.x > 80 * u ? 2 : 1;
}

// ---- the Sculpt tab of the ribbon --------------------------------------------------------------------

bool App::sculptTabOffered() const { return persona_ == Persona::Model && (!sculpt_ || sculpt_->set.newScreen); }

void App::sculptRibbon(ImVec2 pos, ImVec2 size) {
  SculptState& s = sculptState();
  SculptSettings& set = s.set;
  const float u = uiPx(), row = 26 * u, high = 80 * u, icon = 32 * u;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(pos, {pos.x + size.x, pos.y + size.y}, ImGui::GetColorU32(ImGuiCol_ChildBg));
  dl->AddLine({pos.x, pos.y + size.y - 1}, {pos.x + size.x, pos.y + size.y - 1}, ImGui::GetColorU32(ImGuiCol_Border));
  const float titleY = pos.y + size.y - nameSize() - 3 * u, top = pos.y + 3 * u;
  float x = pos.x + 6 * u;
  auto tip = [](const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", text);
  };
  // A large button: its picture or icon, and its name below.
  auto tile = [&](const char* label, const char* iconName, WGPUTextureView picture, const char* text, float width) {
    const ImVec2 at{x, top};
    ImGui::SetCursorScreenPos(at);
    const bool pressed = ImGui::InvisibleButton(label, {width, high});
    if (ImGui::IsItemHovered()) dl->AddRectFilled(at, {at.x + width, at.y + high}, ImGui::GetColorU32(ImGuiCol_ButtonHovered), 4 * u);
    tip(text);
    const ImVec2 p{at.x + (width - icon) / 2, at.y + 4 * u};
    if (picture) dl->AddImage(reinterpret_cast<ImTextureID>(picture), p, {p.x + icon, p.y + icon});
    else drawIcon3d(dl, iconName, p, icon, ImGui::GetColorU32(ImGuiCol_Text), iconAccent());
    nameBelow(dl, label, {at.x + width / 2, at.y + icon + 6 * u}, width, ImGui::GetColorU32(ImGuiCol_Text));
    x += width;
    return pressed;
  };
  // A small one in a column of three.
  auto small = [&](const char* label, int line, float width, const char* text, bool on = false) {
    ImGui::SetCursorScreenPos({x, top + float(line) * row});
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.10f, 1)), ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    const bool pressed = ImGui::Button(label, {width, row - 3 * u});
    if (on) ImGui::PopStyleColor(2);
    tip(text);
    return pressed;
  };
  float start = x;
  auto group = [&](const char* title) {  // ends the one just drawn
    nameLine(dl, title, (start + x) / 2, titleY, x - start, ImGui::GetColorU32(ImGuiCol_TextDisabled));
    x += 6 * u;
    dl->AddLine({x, pos.y + 6 * u}, {x, pos.y + size.y - 7 * u}, ImGui::GetColorU32(ImGuiCol_Border));
    x += 7 * u;
    start = x;
  };
  // A narrow window shows the groups that fit; all of it is in the panel on the right too.
  auto fits = [&](float width) { return x + width * u <= pos.x + size.x; };
  ImGui::PushID("sculpt ribbon");
  struct Pop {
    ~Pop() { ImGui::PopID(); }
  } pop;

  if (!s.active()) {
    if (tile("Sculpt", "Sculpt", nullptr, "Sculpt the selected mesh", 90 * u)) sculptStart();
    group("Start");
    return;
  }
  const int b = int(set.brush);
  auto run = [&](const char* line) { sculptIntercept(line); };

  // Nothing has to be accepted: leaving keeps the work, and coming back finds the sculpt as it was.
  if (tile("Leave", "Sculpt", nullptr, "Leave sculpting. The work stays, and you can come back to it as you left it.\nEsc does the same, and so does picking any other tool.", 54 * u))
    return void(sculptLeave(true));
  if (small("Undo", 0, 66 * u, "Ctrl+Z")) sculptUndo(false);
  if (small("Redo", 1, 66 * u, "Ctrl+Y")) sculptUndo(true);
  if (small("Discard", 2, 66 * u, "Put the mesh back as it was when you came in")) ImGui::OpenPopup("discard");
  if (ImGui::BeginPopup("discard")) {
    ImGui::TextUnformatted("Put the mesh back as it was when you came in?");
    if (ImGui::Button("Put it back")) {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      return sculptDiscard();
    }
    ImGui::EndPopup();
  }
  if (!sculpting()) return;
  x += 66 * u;
  group("Sculpt");

  // ---- the brush's numbers: drag along one, double click to type
  const float wide = 118 * u;
  auto number = [&](int line, const char* id, float* value, float speed, float lo, float hi, const char* format, const char* text) {
    ImGui::SetCursorScreenPos({x, top + float(line) * row});
    ImGui::SetNextItemWidth(wide);
    const bool changed = ImGui::DragFloat(id, value, speed, lo, hi, format, ImGuiSliderFlags_AlwaysClamp);
    tip(text);
    return changed;
  };
  number(0, "##size", &set.size, 1.0f, 1, 1000, "Draw Size %.0f", "F over the view");
  float z = set.intensity[b] * 100;
  if (number(1, "##z", &z, 0.4f, 0, 100, "Intensity %.0f", "Shift+F over the view")) set.intensity[b] = z / 100;
  number(2, "##focal", &set.focal[b], 0.6f, -100, 100, "Focal %.0f", "How hard the brush's rim is");
  x += wide + 4 * u;
  if (small("ZAdd", 0, 54 * u, "Add (Alt while drawing subtracts)", !set.subtract)) set.subtract = false;
  x += 56 * u;
  if (small("ZSub", 0, 54 * u, "Subtract (Alt while drawing adds)", set.subtract)) set.subtract = true;
  x -= 56 * u;
  {
    sculpt::BrushFeel& feel = set.feel[b];
    ImGui::SetCursorScreenPos({x, top + row});
    ImGui::SetNextItemWidth(110 * u);
    if (ImGui::BeginCombo("##falloff", sculpt::falloffName(feel.falloff))) {
      for (int f = 0; f < int(sculpt::Falloff::Count); ++f)
        if (ImGui::Selectable(sculpt::falloffName(sculpt::Falloff(f)), int(feel.falloff) == f)) feel.falloff = sculpt::Falloff(f);
      ImGui::EndCombo();
    }
    tip("Falloff: how the brush fades to its rim");
  }
  if (small("Front only", 2, 110 * u, "The brush leaves the far side alone", set.frontOnly)) set.frontOnly = !set.frontOnly;
  x += 110 * u;
  group("Brush");

  if (fits(172)) {
    static const char* strokes[] = {"Dots", "DragRect", "Spray"};
    auto popup = [&](const char* id, float width, const std::function<void()>& body) {
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8 * u, 8 * u});
      if (ImGui::BeginPopup(id)) {
        ImGui::Dummy({width, 0});
        body();
        ImGui::EndPopup();
      }
      ImGui::PopStyleVar();
    };
    if (tile(strokes[int(set.stroke)], "Polyline", nullptr, "Stroke: dots, a stamp dragged out, or spray", 58 * u)) ImGui::OpenPopup("stroke");
    popup("stroke", 260 * u, [&] { sculptStrokeOptions(); });
    if (tile("Alpha", "Picture", alphaView(gpu_, s, set.alpha[b]), "Alpha: the texture of the brush", 54 * u)) ImGui::OpenPopup("alpha");
    popup("alpha", 290 * u, [&] { sculptAlphaGrid(290 * u); });
    if (tile("Material", "Materials", materialView(gpu_, s, int(set.clay)), "How the clay looks", 58 * u)) ImGui::OpenPopup("material");
    popup("material", 330 * u, [&] { sculptMaterialGrid(330 * u); });
    group("Stroke");
  }
  if (fits(96)) {
    const float each = 28 * u;
    if (small("X", 0, each, "Mirror across X (key X)", set.symX)) set.symX = !set.symX;
    x += each + 2 * u;
    if (small("Y", 0, each, "Mirror across Y", set.symY)) set.symY = !set.symY;
    x += each + 2 * u;
    if (small("Z", 0, each, "Mirror across Z", set.symZ)) set.symZ = !set.symZ;
    x -= 2 * (each + 2 * u);
    if (small("Sculptris", 1, 88 * u, "Sculptris Pro: triangles are added and removed under the brush", set.dyntopo)) set.dyntopo = !set.dyntopo;
    if (small("Lazy", 2, 88 * u, "The brush follows on a string, for steady lines", set.lazy)) set.lazy = !set.lazy;
    x += 88 * u;
    group("Symmetry");
  }
  if (fits(272)) {
    if (tile("Divide", "DivideMesh", nullptr, "Four times the triangles, as a finer level (Ctrl+D)", 52 * u)) run("DivideMesh");
    if (tile("DynaMesh", "DynaMesh", nullptr, "Remesh evenly, at the resolution in the panel", 66 * u)) run("DynaMesh");
    if (tile("ZRemesher", "ZRemesher", nullptr, "New, orderly faces, to the target in the panel", 68 * u)) run("ZRemesher");
    if (small("Lower", 0, 82 * u, "A coarser level (Shift+D)")) run("SDivLower");
    if (small("Higher", 1, 82 * u, "A finer level (D)")) run("SDivHigher");
    if (small("Decimate", 2, 82 * u, "Fewer triangles, keeping the shape")) run("DecimationMaster");
    x += 82 * u;
    group("Geometry");
  }
  if (fits(64)) {
    if (small("Clear", 0, 58 * u, "Take the mask off")) run("MaskClear");
    if (small("Invert", 1, 58 * u, "Hold what is free")) run("MaskInvert");
    if (small("Blur", 2, 58 * u, "A soft edge to the mask")) run("MaskBlur");
    x += 58 * u;
    group("Mask");
  }
  if (fits(74)) {
    if (small("Wrap", 0, 68 * u, "Strokes stay on the polygroup they begin on and close round the others instead of passing through them", set.wrap)) run("WrapGroups");
    if (small("Colours", 1, 68 * u, "Show the polygroups in their colours", set.groupColours)) set.groupColours = !set.groupColours;
    if (small("Paint", 2, 68 * u, "Paint polygroups. The list is in the panel on the right.", set.brush == Brush::PaintGroup)) set.brush = Brush::PaintGroup;
    x += 68 * u;
    group("Groups");
  }
  if (fits(64)) {
    if (small("PolyF", 0, 58 * u, "Show the mesh's faces (Shift+W)", set.polyframe)) set.polyframe = !set.polyframe;
    if (small("Frame", 1, 58 * u, "Fit the piece in the view (the keypad's dot)") && activeView_ >= 0 && activeView_ < int(views_.size()))
      sculptFrameView(views_[std::size_t(activeView_)]);
    if (small("Gizmo", 2, 58 * u, "Arrows, rings and boxes that move what is not masked", s.gizmo)) s.gizmo = !s.gizmo, s.gizmoSeen = std::size_t(-1);
    x += 58 * u;
    group("View");
  }
}

// ---- popups and keys -------------------------------------------------------------------------------

void App::sculptMenu() {
  if (!sculpting()) return;
  SculptState& s = *sculpt_;
  const float u = uiPx();
  if (s.menu) ImGui::SetNextWindowPos(s.menuAt), ImGui::OpenPopup("sculptmenu"), s.menu = false;
  if (ImGui::BeginPopup("sculptmenu")) {
    const int b = int(s.set.brush);
    {
      FaintGrab faint;  // has to be undone before the popup ends
      ImGui::SetNextItemWidth(402 * u);
      ImGui::SliderFloat("##size", &s.set.size, 1, 500, "Draw Size %.0f", ImGuiSliderFlags_Logarithmic);
      ImGui::SetNextItemWidth(402 * u);
      float z = s.set.intensity[b] * 100;
      if (ImGui::SliderFloat("##z", &z, 0, 100, "Z Intensity %.0f")) s.set.intensity[b] = z / 100;
      sculptPalette(402 * u);
    }
    ImGui::EndPopup();
  }

  if (s.palette) {
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({std::min(s.quickAt.x, screen.x - 640 * u), std::min(s.quickAt.y, screen.y - 520 * u)});
    ImGui::OpenPopup("brushpalette");
    s.palette = false;
    s.typed.clear();
  }
  s.paletteUp = false;
  if (ImGui::BeginPopup("brushpalette")) {
    s.paletteUp = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !s.typed.empty()) s.typed.pop_back();
    // Two letters that name one brush take it at once, as in ZBrush.
    if (s.typed.size() >= 2) {
      for (int b = 0; b < SculptSettings::kBrushes; ++b)
        if (s.typed.substr(s.typed.size() - 2) == kCodes[b]) s.set.brush = Brush(b), ImGui::CloseCurrentPopup();
      s.typed.clear();
    }
    ImGui::TextDisabled(s.typed.empty() ? "Click a brush, or type its two letters" : "%s...", s.typed.c_str());
    sculptPalette(618 * u, s.typed);
    ImGui::EndPopup();
  }

  if (s.quick) {
    ImGui::SetNextWindowPos({s.quickAt.x - 130 * u, s.quickAt.y - 14 * u});
    ImGui::OpenPopup("sculptquick");
  }
  if (ImGui::BeginPopup("sculptquick")) {
    static int which = 1;
    if (s.quick) which = s.quick;
    const int b = int(s.set.brush);
    auto faint = std::make_unique<FaintGrab>();  // has to be undone before the popup ends
    ImGui::SetNextItemWidth(260 * u);
    if (which == 1) ImGui::SliderFloat("##v", &s.set.size, 1, 500, "Draw Size %.0f", ImGuiSliderFlags_Logarithmic);
    else if (which == 2) {
      float z = s.set.intensity[b] * 100;
      if (ImGui::SliderFloat("##v", &z, 0, 100, "Z Intensity %.0f")) s.set.intensity[b] = z / 100;
    } else {
      ImGui::SliderFloat("##v", &s.set.focal[b], -100, 100, "Focal Shift %.0f");
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) ImGui::CloseCurrentPopup();
    faint.reset();
    ImGui::EndPopup();
  }
  s.quick = 0;
}

// ZBrush's single keys, while the pointer is over a view and nothing is typed on the command line.
void App::sculptKeys(bool cmdFree) {
  if (!sculpting()) return;
  SculptState& s = *sculpt_;
  ImGuiIO& io = ImGui::GetIO();
  if (s.paletteUp) {
    for (ImWchar c : io.InputQueueCharacters)
      if (c < 128 && std::isalpha(int(c))) s.typed += char(std::toupper(int(c)));
    io.InputQueueCharacters.resize(0);
    return;
  }
  if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
  if (s.adjust && s.cursorView < 0) s.adjust = 0;  // the pointer left the views: keep what it had reached
  if (s.set.newScreen && s.adjust) {  // the key held down repeats: nothing more to do with it
    io.InputQueueCharacters.resize(0);
    return;
  }
  if (s.set.newScreen && s.cursorView >= 0 && ImGui::IsKeyPressed(ImGuiKey_KeypadDecimal, false)) sculptFrameView(views_[std::size_t(s.cursorView)]);
  if (s.cursorView < 0 || s.cursorView >= int(std::size(views_))) return;
  if (io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_D, false)) sculptIntercept("DivideMesh");
  if (!cmdFree || io.KeyCtrl || io.InputQueueCharacters.Size != 1 || io.InputQueueCharacters[0] >= 128) return;
  const ImVec2 mouse = io.MousePos;
  const char c = char(io.InputQueueCharacters[0]);
  if (c == 'b' || c == 'B') s.palette = true, s.quickAt = mouse;
  else if (c == 's' || c == 'S') s.quick = 1, s.quickAt = mouse;
  else if (c == 'u' || c == 'U') s.quick = 2, s.quickAt = mouse;
  else if (c == 'o' || c == 'O') s.quick = 3, s.quickAt = mouse;
  else if (c == 'x' || c == 'X') s.set.symX = !s.set.symX, print(s.set.symX ? "Mirror across X on" : "Mirror across X off");
  else if (s.set.newScreen && (c == 'f' || c == 'F')) {  // Blender's: size; with Shift, strength
    s.adjust = c == 'f' ? 1 : 2, s.adjustFrom = mouse, s.adjustMoved = false;
    s.adjustWas = c == 'f' ? s.set.size : s.set.intensity[int(s.set.brush)];
  } else if (s.set.newScreen && c == 'W') s.set.polyframe = !s.set.polyframe;  // Shift+W
  else if (c == 'F') s.set.polyframe = !s.set.polyframe;  // Shift+F
  else if (c == 'd') sculptIntercept("SDivHigher");
  else if (c == 'D') sculptIntercept("SDivLower");
  else if (c == 'f') sculptFrameView(views_[std::size_t(s.cursorView)]);
  else if (c == ' ') s.menu = true, s.menuAt = mouse;
  else return;
  io.InputQueueCharacters.resize(0);
}

}  // namespace ak::app
