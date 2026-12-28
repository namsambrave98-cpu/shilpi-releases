// The Sculpt screen's pickers, laid out as ZBrush has them: brush, stroke, alpha and material down
// the left of the view, the brush numbers along its top, a palette of brush pictures (B), the brush
// wall in the side panel, and the single-key sliders.
#include "app.hpp"

#include "file_dialog.hpp"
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
    if (pictureButton("alpha", alphaView(gpu_, s, i), side, s.set.alpha[b] == i)) s.set.alpha[b] = i;
    if (!a) ImGui::GetWindowDrawList()->AddText({p.x + 16 * u, p.y + side / 2 - ImGui::GetFontSize() / 2}, IM_COL32(210, 210, 210, 255), "Off");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", a ? a->name.c_str() : "No alpha");
    ImGui::PopID();
  }
  if (ImGui::Button("Import a picture as alpha...")) {
    const std::string path = openFileDialog("Alpha picture", {{"Pictures", {"png", "jpg", "jpeg", "bmp", "tga", "psd"}}});
    if (!path.empty()) {
      int w = 0, h = 0, n = 0;
      if (unsigned char* grey = stbi_load(path.c_str(), &w, &h, &n, 1)) {
        const auto slash = path.find_last_of("/\\");
        s.loaded.push_back(sculpt::alphaFromGrey(path.substr(slash == std::string::npos ? 0 : slash + 1), w, h, grey));
        stbi_image_free(grey);
        s.set.alpha[b] = s.alphaCount() - 1;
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
  const bool done = toggle("Done", false, "Keep the sculpted mesh");
  ImGui::PopStyleVar();
  ImGui::PopID();
  if (done) sculptFinish(true);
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
  else if (c == 'F') s.set.polyframe = !s.set.polyframe;  // Shift+F
  else if (c == 'd') sculptIntercept("SDivHigher");
  else if (c == 'D') sculptIntercept("SDivLower");
  else if (c == 'f') sculptFrameView(views_[std::size_t(s.cursorView)]);
  else if (c == ' ') s.menu = true, s.menuAt = mouse;
  else return;
  io.InputQueueCharacters.resize(0);
}

}  // namespace ak::app
