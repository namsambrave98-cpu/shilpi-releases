// Letters, arrowheads, masks, dots and hatch backgrounds, drawn over a view. Their lines are part
// of the object and drawn with the rest of the model.
#include "app.hpp"

#include <akriti/annotation.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/drafting.hpp>
#include <akriti/hatching.hpp>
#include <akriti/sections.hpp>

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <map>

namespace ak::app {

namespace {
ImU32 u32(const Color& c, int alpha = 255) { return IM_COL32(c.r, c.g, c.b, alpha); }
}  // namespace

void App::drawAnnotation(ViewPanel& v, ImDrawList* dl, ObjectId id, const Annotation& given, const Color& c, const Projector& proj) const {
  const float u = uiPx();
  // Letters that turn to the viewer, or that would be read in a mirror from this side.
  std::optional<Annotation> turned;
  if (given.kind != "Dot" && !given.runs.empty() && !given.styled.count("OnPage")) {
    const Plane sc{v.cam.eye(), v.cam.right(), v.cam.up()};
    if (id != kNoObject) turned = annotation::facing(given, sc.xAxis, sc.yAxis);
    const Annotation& now = turned ? *turned : given;
    const auto& r = now.runs.front();
    const Vec3 up = now.plane.normal().cross(r.dir).normalized() * r.height;
    ImVec2 p, q, s;
    if (proj(r.at, p) && proj(r.at + r.dir * r.height, q) && proj(r.at + up, s) && (q.x - p.x) * (s.y - p.y) - (q.y - p.y) * (s.x - p.x) > 1e-6f) turned = annotation::turnedOver(now, q.x > p.x);
  }
  const Annotation& a = turned ? *turned : given;
  auto polygon = [&](const std::vector<Vec3>& loop, ImU32 colour) {
    std::vector<ImVec2> q;
    for (auto& p : loop) {
      ImVec2 s;
      if (!proj(p, s)) return;
      q.push_back(s);
    }
    if (q.size() < 3) return;
    // Filled the same whichever way round it is seen.
    float area = 0;
    for (std::size_t i = 0; i < q.size(); ++i) area += q[i].x * q[(i + 1) % q.size()].y - q[(i + 1) % q.size()].x * q[i].y;
    if (area < 0) std::reverse(q.begin(), q.end());
    dl->AddConvexPolyFilled(q.data(), int(q.size()), colour);
  };

  if (a.kind == "Dot") {
    ImVec2 p;
    if (a.points.empty() || !proj(a.points[0], p)) return;
    const float size = float(std::clamp(annotation::number(a, "TextHeight"), 4.0, 200.0)) * u * 0.9f;
    ImFont* font = ImGui::GetFont();
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, a.display.c_str());
    ImVec2 lo{p.x - ts.x / 2 - 5 * u, p.y - ts.y / 2 - 2 * u}, hi{p.x + ts.x / 2 + 5 * u, p.y + ts.y / 2 + 2 * u};
    dl->AddRectFilled(lo, hi, u32(c), (hi.y - lo.y) * 0.4f);
    const bool dark = c.r * 3 + c.g * 6 + c.b < 1280;
    dl->AddText(font, size, {lo.x + 5 * u, lo.y + 2 * u}, dark ? IM_COL32(255, 255, 255, 255) : IM_COL32(20, 20, 20, 255), a.display.c_str());
    if (id != kNoObject) {
      ViewPanel::TextBox box{id, {}};
      box.q[0] = lo, box.q[1] = {hi.x, lo.y}, box.q[2] = hi, box.q[3] = {lo.x, hi.y};
      v.textBoxes.push_back(box);
    }
    return;
  }

  for (auto& f : a.fills)
    if (f.mask) polygon(f.loop, f.color ? u32(*f.color) : ImGui::ColorConvertFloat4ToU32({v.opt.background[0], v.opt.background[1], v.opt.background[2], 1}));
  for (auto& f : a.fills)
    if (!f.mask) polygon(f.loop, u32(c));

  // Letters.
  const Vec3 n = a.plane.normal();
  const bool plain = annotation::plainFont(a);
  for (int i = 0; i < int(a.runs.size()); ++i) {
    auto& r = a.runs[std::size_t(i)];
    if (r.text.empty()) continue;
    const double w = annotation::textWidth(a, r.text, r.look) * r.height;
    const Vec3 up = n.cross(r.dir).normalized(), start = r.at - r.dir * (r.align < 0 ? 0 : r.align == 0 ? w / 2 : w);
    ImVec2 b, e, t;
    if (!proj(start, b) || !proj(start + r.dir * w, e) || !proj(start + up * r.height, t)) continue;
    const float cap = std::hypot(t.x - b.x, t.y - b.y), wide = std::hypot(e.x - b.x, e.y - b.y);
    if (id != kNoObject && wide > 1) {
      ViewPanel::TextBox box{id, {}};
      ImVec2 h{t.x - b.x, t.y - b.y};
      box.q[0] = {b.x - h.x * 0.25f, b.y - h.y * 0.25f}, box.q[1] = {e.x - h.x * 0.25f, e.y - h.y * 0.25f};
      box.q[2] = {e.x + h.x * 1.15f, e.y + h.y * 1.15f}, box.q[3] = {b.x + h.x * 1.15f, b.y + h.y * 1.15f};
      v.textBoxes.push_back(box);
    }
    if (cap < 2.5f) {  // too small to read: a grey bar
      if (wide > 1) dl->AddLine({(b.x + b.x + t.x - b.x) / 2, (b.y + t.y) / 2}, {e.x + (t.x - b.x) / 2, e.y + (t.y - b.y) / 2}, u32(c, 110), std::max(1.0f, cap * 0.6f));
      continue;
    }
    if (plain && cap < 220) {
      // The screen font, set to the width the letters take in the drawing.
      ImFont* font = ImGui::GetFont();
      const float size = cap / 0.72f;
      ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, r.text.c_str());
      if (ts.x < 0.5f) continue;
      const float sx = wide / ts.x;
      const ImVec2 x{(e.x - b.x) / wide, (e.y - b.y) / wide}, y{(b.x - t.x) / cap, (b.y - t.y) / cap};  // right, and down
      const int v0 = dl->VtxBuffer.Size;
      const ImVec2 o{std::floor(b.x), std::floor(b.y)};
      // The letters are laid out first and moved after, so they must not be cut to the view until then.
      const ImVec4 clip = dl->_CmdHeader.ClipRect;
      dl->PushClipRectFullScreen();
      const ImVec4 full = dl->_CmdHeader.ClipRect;
      dl->AddText(font, size, o, u32(c), r.text.c_str());
      for (int k = dl->CmdBuffer.Size - 1; k >= 0 && !std::memcmp(&dl->CmdBuffer[k].ClipRect, &full, sizeof full); --k) dl->CmdBuffer[k].ClipRect = clip;
      dl->PopClipRect();
      const float base = size * 0.76f;                      // from the top of the line to the baseline
      for (int k = v0; k < dl->VtxBuffer.Size; ++k) {
        ImVec2 p = dl->VtxBuffer[k].pos;
        const float lx = (p.x - o.x) * sx, ly = p.y - o.y - base;
        dl->VtxBuffer[k].pos = {b.x + x.x * lx + y.x * ly, b.y + x.y * lx + y.y * ly};
      }
      continue;
    }
    auto l = annotation::letters(a, cap < 14 ? 0 : cap < 60 ? 1 : 2, i);
    for (auto& s : l.strokes) {
      std::vector<ImVec2> q;
      for (auto& p : s) {
        ImVec2 m;
        if (!proj(p, m)) break;
        q.push_back(m);
      }
      if (q.size() > 1) dl->AddPolyline(q.data(), int(q.size()), u32(c), 0, std::max(1.0f, u));
    }
    const ImU32 k = u32(c);
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    for (auto& f : l.fills) {
      ImVec2 q[4];
      bool ok = true;
      for (int j = 0; j < 4; ++j) ok = ok && proj(f[std::size_t(j)], q[j]);
      if (!ok) continue;
      dl->PrimReserve(6, 4);
      dl->PrimQuadUV(q[0], q[1], q[2], q[3], white, white, white, white, k);
    }
  }
}

void App::drawCurveArrows(const Object& o, ImDrawList* dl, const Color& c, const Projector& proj) const {
  for (auto& f : drafting::curveArrows(o)) {
    ImVec2 q[64];
    int n = 0;
    for (auto& p : f)
      if (n < 64 && proj(p, q[n])) ++n;
    if (n > 2) dl->AddConvexPolyFilled(q, n, u32(c));
  }
}

// Coloured hatch backgrounds go over the view, so the lines that lie on them are drawn again on top.
void App::drawHatchBackgrounds(ImDrawList* dl, const std::vector<ObjectId>& ids, const Projector& proj) const {
  struct Kept {
    std::uint64_t revision = 0;
    std::vector<std::array<Vec3, 4>> pieces;
    std::vector<Color> colours;               // of a gradient, one to a piece
  };
  static std::map<ObjectId, Kept> kept;
  std::vector<BBox> over;
  const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
  for (auto id : ids) {
    auto o = doc_.get(id);
    if (!o || !o->drafting || !o->drafting->fill || !(o->drafting->fill->background || o->drafting->fill->gradient) || !doc_.isVisible(*o)) continue;
    const HatchFill& h = *o->drafting->fill;
    auto& k = kept[id];
    if (k.revision != o->revision || k.pieces.empty()) {  // four-sided pieces, worked out once
      k = {o->revision, {}, {}};
      if (h.gradient)
        for (auto& s : hatching::shades(h)) k.pieces.push_back(s.at), k.colours.push_back(s.colour);
      std::vector<std::vector<draft::P2>> loops;
      if (!h.gradient)
        for (auto& l : sections::loops(h.region, h.plane, 0.05)) {
        loops.emplace_back();
        for (auto& p : l) loops.back().push_back({p[0], p[1]});
      }
      for (auto& q : draft::fillPieces(loops, false))
        k.pieces.push_back({h.plane.toWorld(q[0].x, q[0].y), h.plane.toWorld(q[1].x, q[1].y), h.plane.toWorld(q[2].x, q[2].y), h.plane.toWorld(q[3].x, q[3].y)});
    }
    BBox box;
    for (std::size_t n = 0; n < k.pieces.size(); ++n) {
      auto& f = k.pieces[n];
      ImVec2 q[4];
      bool ok = true;
      for (int j = 0; j < 4; ++j) ok = ok && proj(f[std::size_t(j)], q[j]), box.add(f[std::size_t(j)]);
      if (!ok) continue;
      dl->PrimReserve(6, 4);
      dl->PrimQuadUV(q[0], q[1], q[2], q[3], white, white, white, white, u32(n < k.colours.size() ? k.colours[n] : h.background.value_or(Color{})));
    }
    if (box.valid()) over.push_back(box);
  }
  if (over.empty()) return;
  const auto& sel = doc_.selection();
  for (auto id : ids) {
    auto it = cache_.entries().find(id);
    auto o = doc_.get(id);
    if (!o || it == cache_.entries().end() || !it->second.ready || it->second.indexCount || !doc_.isVisible(*o)) continue;
    const BBox& b = it->second.box;
    bool on = false;
    for (auto& r : over)
      on |= b.valid() && b.min.x <= r.max.x + 1e-6 && b.max.x >= r.min.x - 1e-6 && b.min.y <= r.max.y + 1e-6 && b.max.y >= r.min.y - 1e-6 &&
            b.min.z <= r.max.z + 1e-6 && b.max.z >= r.min.z - 1e-6;
    if (!on) continue;
    const ImU32 c = u32(sel.count(id) ? views_[activeView_].opt.selection : doc_.displayColor(*o));
    const auto lines = cache_.lines(it->second);
    for (auto& l : lines->edgePolylines)
      for (std::size_t i = 1; i < l.size(); ++i) {
        ImVec2 p, q;
        if (proj(l[i - 1], p) && proj(l[i], q)) dl->AddLine(p, q, c);
      }
  }
}

}  // namespace ak::app
