// Direct modification: handles on the picked pieces, dragged to their new places.
#include "ui.hpp"

#include <akriti/units.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ak::app {

namespace {

constexpr std::size_t kMostWithHandles = 40;   // more picked than this and the model is only being looked at

std::string xyz(const Vec3& p) {
  char b[96];
  std::snprintf(b, sizeof b, "w%.6f,%.6f,%.6f", p.x, p.y, p.z);
  return b;
}

ImU32 colourOf(const steel::Grip& g) {
  if (g.blue()) return IM_COL32(40, 110, 230, 255);
  if (g.kind == steel::Grip::Start) return IM_COL32(245, 205, 40, 255);
  return IM_COL32(220, 40, 160, 255);
}

}  // namespace

// The command's handle answer for the handles given, those of other pieces than the first by number.
static std::string handleList(const std::vector<std::pair<ObjectId, std::string>>& of) {
  std::string out;
  for (const auto& [id, name] : of) {
    if (!out.empty()) out += ',';
    if (id != of.front().first) out += std::to_string(id) + ':';
    out += name;
  }
  return out;
}

bool App::steelMovePicked() {
  if (persona_ != Persona::Structural || !steel_) return false;
  SteelUi& ui = *steel_;
  std::erase_if(ui.grips, [&](const auto& g) { return !doc_.selection().count(g.first); });
  if (ui.grips.empty() || session_.status() == CommandSession::Status::Collecting) return false;
  const std::vector<std::pair<ObjectId, std::string>> of(ui.grips.begin(), ui.grips.end());
  session_.cplane = views_[activeView_].cam.cplane();
  session_.start("SteelMoveHandle #" + std::to_string(of.front().first) + " " + handleList(of));
  print(std::to_string(of.size()) + (of.size() == 1 ? " handle" : " handles") + " picked: pick where to move from");
  return true;
}

void App::steelDragDone() {
  SteelUi& ui = steelUi();
  if (!ui.drag.on) return;
  ui.drag.on = false;
  views_[ui.drag.view].cam.customCPlane = ui.drag.plane;
  if (ui.drag.snapOff) snaps_.osnap = ui.drag.osnap;
  session_.cplane = views_[activeView_].cam.cplane();
}

bool App::steelHandles(ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered) {
  if (persona_ != Persona::Structural) return false;
  SteelUi& ui = steelUi();
  ImGuiIO& io = ImGui::GetIO();
  const float u = uiPx();
  const bool collecting = session_.status() == CommandSession::Status::Collecting;

  // ---- a drag under way
  if (ui.drag.on) {
    if (ui.drag.view != index) return true;
    const bool ours = collecting && session_.command() && session_.command()->name == "SteelMoveHandle";
    if (!ours) return steelDragDone(), true;   // taken by a typed value, or given up with Esc
    // Shift holds the snaps off while the button is down.
    if (io.KeyShift != ui.drag.snapOff) {
      if (io.KeyShift) ui.drag.osnap = snaps_.osnap, snaps_.osnap = false;
      else snaps_.osnap = ui.drag.osnap;
      ui.drag.snapOff = io.KeyShift;
    }
    const ImVec2 by{io.MousePos.x - ui.drag.press.x, io.MousePos.y - ui.drag.press.y};
    if (std::hypot(by.x, by.y) > 4 * u) ui.drag.moved = true;
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !ui.numberOpen) {
      if (ui.drag.moved && hoverValid_) {
        session_.feedPoint(hoverSnap_.point);
      } else {
        session_.cancel();
        // A click picks the handle; Ctrl or Shift takes more.
        const std::pair<ObjectId, std::string> one{ui.drag.id, ui.drag.name};
        const bool had = ui.grips.count(one);
        if (!io.KeyCtrl && !io.KeyShift) ui.grips.clear();
        if (had) ui.grips.erase(one);
        else ui.grips.insert(one);
        const std::size_t objects = doc_.selection().size(), handles = ui.grips.size();
        print(std::to_string(objects) + (objects == 1 ? " object and " : " objects and ") + std::to_string(handles) +
              (handles == 1 ? " handle selected" : " handles selected"));
      }
      steelDragDone();
    }
    return true;
  }

  // ---- the handles to show
  std::vector<SteelUi::Shown>& shown = ui.shown[index];
  shown.clear();
  std::erase_if(ui.grips, [&](const auto& g) { return !doc_.selection().count(g.first); });
  if (collecting || asking_) return false;
  std::vector<ObjectId> ids;
  std::size_t picked = 0;
  for (ObjectId id : doc_.selection())
    if (steel::entityOf(doc_, id)) {
      ids.push_back(id);
      if (++picked > kMostWithHandles) return false;
    }
  // Smart select: the handles of the piece under the pointer work before it is picked.
  if (ui.smart)
    for (ObjectId id : ui.hoverIds)
      if (!doc_.selection().count(id) && ids.size() <= kMostWithHandles) ids.push_back(id);
  for (ObjectId id : ids) {
    const auto o = doc_.get(id);
    if (!o || !o->steel || !doc_.isSelectable(*o)) continue;
    for (steel::Grip g : steel::handlesOf(*o->steel, ui.direct)) {
      g.at = g.at / units::mm(doc_);  // steel's numbers are millimetres; the screen is in the file's unit
      double sx, sy;
      if (!v.cam.project(g.at, pw, ph, sx, sy)) continue;
      shown.push_back({id, g, {p0.x + float(sx) / scale, p0.y + float(sy) / scale}});
    }
  }
  ui.hot = {kNoObject, ""};
  if (!hovered) return false;
  const float reach = (io.MouseSource == ImGuiMouseSource_TouchScreen ? 24.f : 14.f) * u / 2 + 2 * u;
  float best = reach;
  const SteelUi::Shown* hit = nullptr;
  for (const auto& s : shown) {
    const float d = std::hypot(s.screen.x - io.MousePos.x, s.screen.y - io.MousePos.y);
    // A corner or end goes before a middle lying on it.
    if (d < best || (hit && d <= best + 1 && hit->grip.blue() && !s.grip.blue())) best = d, hit = &s;
  }
  if (!hit) return false;
  ui.hot = {hit->id, hit->grip.name};
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) {
    ui.drag = {};
    ui.drag.on = true, ui.drag.view = index, ui.drag.id = hit->id, ui.drag.name = hit->grip.name;
    ui.drag.from = hit->grip.at, ui.drag.press = io.MousePos, ui.drag.plane = v.cam.customCPlane;
    // The point runs on the work plane through the handle, or on the screen's own when that
    // plane is seen nearly edge on.
    Plane plane = v.cam.cplane();
    if (std::fabs(plane.normal().dot(v.cam.forward())) < std::sin(10.0 * 3.14159265358979 / 180))
      plane.xAxis = v.cam.right(), plane.yAxis = v.cam.up();
    plane.origin = hit->grip.at;
    v.cam.customCPlane = plane;
    activeView_ = index;
    std::vector<std::pair<ObjectId, std::string>> of{{hit->id, hit->grip.name}};
    if (ui.grips.count({hit->id, hit->grip.name}))
      for (const auto& g : ui.grips)
        if (g != std::make_pair(hit->id, hit->grip.name)) of.push_back(g);
    session_.cplane = plane;
    session_.start("SteelMoveHandle #" + std::to_string(of.front().first) + " " + handleList(of) + " " + xyz(hit->grip.at));
    if (session_.status() != CommandSession::Status::Collecting) steelDragDone();
  }
  return true;
}

// The handles, the distances while one is dragged and the length of a picked member.
void App::steelHandlesDraw(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) const {
  if (!steel_) return;
  const SteelUi& ui = *steel_;
  const float u = uiPx();
  auto at = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {p0.x + float(sx) / scale, p0.y + float(sy) / scale};
    return true;
  };
  auto square = [&](ImVec2 c, ImU32 colour, bool big, bool filled) {
    const float r = (big ? 6.5f : 4.5f) * u;
    if (filled) dl->AddRectFilled({c.x - r, c.y - r}, {c.x + r, c.y + r}, colour);
    else dl->AddRectFilled({c.x - r, c.y - r}, {c.x + r, c.y + r}, IM_COL32(255, 255, 255, 190));
    dl->AddRect({c.x - r, c.y - r}, {c.x + r, c.y + r}, colour, 0, 0, 2 * u);
  };
  auto label = [&](ImVec2 c, const std::string& text, ImU32 colour) {
    const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
    dl->AddRectFilled({c.x - 3 * u, c.y - 2 * u}, {c.x + ts.x + 3 * u, c.y + ts.y + 2 * u}, IM_COL32(255, 255, 255, 225), 2 * u);
    dl->AddText(c, colour, text.c_str());
  };
  if (const auto it = ui.dims.find(index); it != ui.dims.end() && it->second.on && !ui.drag.on) {
    const SteelUi::Dimension& dim = it->second;
    const ImU32 ink = IM_COL32(30, 60, 140, 255);
    dl->AddLine(dim.a, dim.c, ink, u), dl->AddLine(dim.b, dim.d, ink, u), dl->AddLine(dim.c, dim.d, ink, 1.4f * u);
    const ImVec2 ts = ImGui::CalcTextSize(dim.text.c_str());
    dl->AddRectFilled({dim.at.x - 4 * u, dim.at.y - 3 * u}, {dim.at.x + ts.x + 4 * u, dim.at.y + ts.y + 3 * u},
                      dim.hot ? IM_COL32(255, 228, 190, 250) : IM_COL32(255, 255, 255, 230), 3 * u);
    dl->AddText(dim.at, ink, dim.text.c_str());
  }
  if (ui.drag.on) {
    if (ui.drag.view != index || !hoverValid_ || !ui.drag.moved) return;
    // How far, split along the model's axes, then straight.
    const Vec3 a = ui.drag.from, b = hoverSnap_.point;
    const double mm = units::mm(doc_);  // distances are told in millimetres, as all steel lengths are
    const Vec3 x{b.x, a.y, a.z}, y{b.x, b.y, a.z};
    const struct {
      Vec3 from, to;
      ImU32 colour;
      const char* name;
    } legs[] = {{a, x, IM_COL32(215, 45, 45, 255), "x"}, {x, y, IM_COL32(40, 150, 60, 255), "y"},
                {y, b, IM_COL32(40, 90, 220, 255), "z"}, {a, b, IM_COL32(200, 30, 190, 255), ""}};
    float row = 0;
    for (const auto& leg : legs) {
      const double length = (leg.to - leg.from).length() * mm;
      ImVec2 s, e;
      if (length < 0.5 || !at(leg.from, s) || !at(leg.to, e)) continue;
      dl->AddLine(s, e, leg.colour, 1.6f * u);
      char text[48];
      std::snprintf(text, sizeof text, "%s%s%.0f", leg.name, leg.name[0] ? " " : "", length);
      ImVec2 c;
      if (at(b, c)) label({c.x + 18 * u, c.y - 100 * u + row}, text, leg.colour), row += ImGui::GetTextLineHeight() + 5 * u;
    }
    return;
  }
  const auto found = ui.shown.find(index);
  if (found != ui.shown.end())
  for (const auto& s : found->second) {
    const bool hot = ui.hot.first == s.id && ui.hot.second == s.grip.name, on = ui.grips.count({s.id, s.grip.name}) > 0;
    square(s.screen, colourOf(s.grip), hot || on, on);
  }
  if (session_.status() == CommandSession::Status::Collecting || doc_.selection().size() > kMostWithHandles) return;
  // A piece a component made has no handles: say why, rather than leave it looking broken.
  if (doc_.selection().size() == 1) {
    const ObjectId id = *doc_.selection().begin();
    const steel::Entity* e = steel::entityOf(doc_, id);
    if (e && e->owner != kNoObject && e->as<steel::PartData>()) {
      const steel::Entity* j = steel::entityOf(doc_, e->owner);
      ImVec2 c;
      if (j && j->as<steel::JointData>() && at(e->as<steel::PartData>()->points.front() / units::mm(doc_), c)) {
        const auto* joint = j->as<steel::JointData>();
        label({c.x + 12 * u, c.y + 12 * u}, "Made by " + joint->name + " " + std::to_string(joint->number) + ". Change the component to change it.",
              IM_COL32(20, 20, 20, 255));
      }
    }
  }
}

// The length of the one picked member, as a dimension beside it that can be typed over.
// Placed here, ahead of the view's own clicks, and drawn with the handles.
bool App::steelLengthDimension(const ViewPanel& v, int index, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered) {
  SteelUi& ui = steelUi();
  SteelUi::Dimension& dim = ui.dims[index];
  dim = {};
  if (persona_ != Persona::Structural || !ui.direct || index != activeView_ || ui.drag.on || doc_.selection().size() != 1 ||
      session_.status() == CommandSession::Status::Collecting)
    return false;
  const ObjectId id = *doc_.selection().begin();
  const steel::Entity* e = steel::entityOf(doc_, id);
  if (!e || e->owner != kNoObject) return false;
  const steel::PartData* p = e->as<steel::PartData>();
  if (!p || p->form == steel::PartData::PlateForm || p->points.size() != 2) return false;
  double ax, ay, bx, by;
  const double mm = units::mm(doc_);
  if (!v.cam.project(p->points[0] / mm, pw, ph, ax, ay) || !v.cam.project(p->points[1] / mm, pw, ph, bx, by)) return false;
  const ImVec2 a{p0.x + float(ax) / scale, p0.y + float(ay) / scale}, b{p0.x + float(bx) / scale, p0.y + float(by) / scale};
  const float len = std::hypot(b.x - a.x, b.y - a.y), u = uiPx();
  if (len < 60 * u) return false;
  // Above the member, clear of it.
  ImVec2 out{(b.y - a.y) / len, -(b.x - a.x) / len};
  if (out.y > 0) out = {-out.x, -out.y};
  const float off = 30 * u;
  dim.on = true, dim.a = a, dim.b = b;
  dim.c = {a.x + out.x * off, a.y + out.y * off}, dim.d = {b.x + out.x * off, b.y + out.y * off};
  char text[32];
  std::snprintf(text, sizeof text, "%.0f", (p->points[1] - p->points[0]).length());
  dim.text = text;
  const ImVec2 ts = ImGui::CalcTextSize(text);
  dim.at = {(dim.c.x + dim.d.x) / 2 - ts.x / 2 + out.x * 12 * u, (dim.c.y + dim.d.y) / 2 - ts.y / 2 + out.y * 12 * u};
  dim.hot = hovered && ImGui::IsMouseHoveringRect({dim.at.x - 4 * u, dim.at.y - 3 * u}, {dim.at.x + ts.x + 4 * u, dim.at.y + ts.y + 3 * u}, false);
  if (dim.hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    ui.lengthOf = id, ui.lengthText = text, ui.lengthFresh = true, ui.lengthAt = {dim.at.x, dim.at.y + ts.y + 8 * u};
    ui.startLeft = a.x <= b.x;  // the arrows point the way the ends lie on screen
    focusInput_ = false;        // the command line leaves the keys to the box
  }
  return dim.hot;
}

// The box a new length is typed in, with the end that moves.
void App::steelLengthBox() {
  SteelUi& ui = steelUi();
  if (ui.lengthOf == kNoObject) return;
  const steel::Entity* e = steel::entityOf(doc_, ui.lengthOf);
  const steel::PartData* p = e ? e->as<steel::PartData>() : nullptr;
  if (!p || p->points.size() != 2 || !doc_.selection().count(ui.lengthOf)) return void(ui.lengthOf = kNoObject);
  const float u = uiPx();
  ImGui::SetNextWindowPos(ui.lengthAt);
  ImGui::Begin("##steellength", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
  ImGui::TextUnformatted("New length, then Enter");
  ImGui::SetNextItemWidth(190 * u);
  const bool fresh = ui.lengthFresh;
  if (fresh) ImGui::SetKeyboardFocusHere(), ui.lengthFresh = false;
  bool enter = ImGui::InputText("##length", &ui.lengthText, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  ImGui::TextUnformatted("Which end moves:");
  const int left = ui.startLeft ? 0 : 1, right = 1 - left;   // 0 the start, 1 the end
  auto choice = [&](const char* name, int what) {
    if (ImGui::RadioButton(name, ui.lengthEnd == what)) ui.lengthEnd = what;
  };
  choice("< Left", left);
  ImGui::SameLine();
  choice("Both", 2);
  ImGui::SameLine();
  choice("Right >", right);
  const bool away = !fresh && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsMouseClicked(0);
  ImGui::End();
  if (enter) {
    double want = 0;
    const Vec3 a = p->points[0], b = p->points[1];
    const Vec3 way = (b - a).normalized();
    if (parseLengthText(ui.lengthText, LengthUnit::Millimetre, want) && want >= 1) {
      const double more = want - (b - a).length();
      const Vec3 start = ui.lengthEnd == 0 ? a - way * more : ui.lengthEnd == 2 ? a - way * (more / 2) : a;
      const Vec3 end = ui.lengthEnd == 1 ? b + way * more : ui.lengthEnd == 2 ? b + way * (more / 2) : b;
      steel::Entity n = *e;
      n.as<steel::PartData>()->points = {start, end};
      Transaction tx(doc_, "Change length");
      steel::update(doc_, ui.lengthOf, n);
    } else {
      print("Type a length of at least 1 mm");
    }
    ui.lengthOf = kNoObject;
  } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || away) {
    ui.lengthOf = kNoObject;
  }
}

}  // namespace ak::app
