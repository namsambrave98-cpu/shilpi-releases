#include "icon_draw.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

namespace ak::app::art {

namespace {
Style style_ = Style::Shade;
std::uint32_t accent_ = 0;

using Key = std::tuple<int, int, bool, std::uint32_t, std::string, const char*>;   // style, size, dark, accent, name, older drawing
std::map<Key, ImFontAtlasRectId> kept_;
}  // namespace

void setLook(Style style, std::uint32_t accent) {
  if (style == style_ && accent == accent_) return;
  style_ = style, accent_ = accent;
  // The room of the old ones is given back.
  for (auto& [k, id] : kept_)
    if (id != ImFontAtlasRectId_Invalid) ImGui::GetIO().Fonts->RemoveCustomRect(id);
  kept_.clear();
}
Style look() { return style_; }

bool draw(ImDrawList* dl, const std::string& name, const char* old, ImVec2 at, float size, ImU32 ink) { return drawIn(dl, style_, name, old, at, size, ink); }

bool drawIn(ImDrawList* dl, Style style, const std::string& name, const char* old, ImVec2 at, float size, ImU32 ink) {
  const int px = std::clamp(int(std::lround(size)), 10, 256);
  const int bright = int(ink & 255) + int((ink >> 8) & 255) + int((ink >> 16) & 255);
  const bool dark = bright > 384;
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  auto [it, fresh] = kept_.try_emplace(Key{int(style), px, dark, accent_, name, old}, ImFontAtlasRectId_Invalid);
  ImFontAtlasRect r;
  if (fresh) {
    const auto rgba = picture({name, px, dark, style, accent_, old});
    if (!rgba.empty() && atlas->TexData && atlas->TexData->BytesPerPixel == 4) {
      it->second = atlas->AddCustomRect(px, px, &r);
      if (it->second != ImFontAtlasRectId_Invalid)
        for (int y = 0; y < px; ++y) std::memcpy(atlas->TexData->GetPixelsAt(r.x, r.y + y), rgba.data() + std::size_t(y) * std::size_t(px), std::size_t(px) * 4);
    }
  }
  if (it->second == ImFontAtlasRectId_Invalid || !atlas->GetCustomRect(it->second, &r)) return false;
  // On whole pixels, so that a line stays as sharp as it was made.
  const ImVec2 p{std::round(at.x + (size - float(px)) / 2), std::round(at.y + (size - float(px)) / 2)};
  dl->AddImage(atlas->TexRef, p, {p.x + float(px), p.y + float(px)}, r.uv0, r.uv1, (ink & IM_COL32_A_MASK) | IM_COL32(255, 255, 255, 0));
  return true;
}

}  // namespace ak::app::art
