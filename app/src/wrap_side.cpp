// The Wrap tab's place on the left side: a mesh becomes surfaces in one press, or stage by stage. Each stage is a row
// with its picture; one of them is open at a time and shows its settings. The floating window shows the same.
#include "reverse_panel.hpp"

#include "icon_draw.hpp"
#include "icons3d.hpp"
#include "motion.hpp"
#include "tool_text.hpp"

#include <akriti/mesh.hpp>

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>

namespace ak::app {
namespace {

ImU32 col(ImGuiCol c, float a = 1) { return ImGui::GetColorU32(c, a); }
constexpr ImU32 kAccent = IM_COL32(217, 115, 26, 255);

std::string number(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.4g", v);
  return b;
}
std::string plain(std::size_t n) {  // 12,345
  std::string s = std::to_string(n);
  for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(std::size_t(i), ",");
  return s;
}

// The name at the left, what is set for it at the right.
void label(const char* name, const char* tip, float share = 0.44f) {
  ImGui::AlignTextToFramePadding();
  const float x = ImGui::GetCursorPosX(), wide = ImGui::GetContentRegionAvail().x;
  ImGui::TextUnformatted(name);
  if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
  ImGui::SameLine(x + std::floor(wide * (1 - share)));
  ImGui::SetNextItemWidth(-FLT_MIN);
}

// A value that is worked out unless "Auto" is unticked.
bool automatic(const char* name, const char* tip, bool& on, const std::function<void()>& field) {
  ImGui::PushID(name);
  label(name, tip, 0.65f);
  const float tick = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Auto").x + ImGui::GetStyle().ItemSpacing.x;
  ImGui::BeginDisabled(on);
  ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - tick, 30.f));
  field();
  ImGui::EndDisabled();
  ImGui::SameLine();
  const bool turned = ImGui::Checkbox("Auto", &on);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Worked out from the mesh and the tolerance.");
  ImGui::PopID();
  return turned;
}

void slider(const char* name, const char* tip, double& v, float from, float to, const char* format, ImGuiSliderFlags flags = 0) {
  ImGui::PushID(name);
  label(name, tip);
  float f = float(v);
  if (ImGui::SliderFloat("##v", &f, from, to, format, flags)) v = f;
  ImGui::PopID();
}

void most(const char* name, const char* tip, int& v, int least) {
  ImGui::PushID(name);
  label(name, tip);
  ImGui::InputInt("##v", &v, 0, 0, 0);
  if (v == 0 && !ImGui::IsItemActive()) {
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(), pad = ImGui::GetStyle().FramePadding;
    ImGui::GetWindowDrawList()->AddRectFilled({a.x + 1, a.y + 1}, {b.x - 1, b.y - 1}, col(ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);
    ImGui::GetWindowDrawList()->AddText({a.x + pad.x, a.y + pad.y}, col(ImGuiCol_TextDisabled), "No limit");
  }
  v = v <= 0 ? 0 : std::max(v, least);
  ImGui::PopID();
}

// The one thing to press, in the colour of what is picked, with its picture.
bool primary(const char* name, float s) {
  const ImVec2 p = ImGui::GetCursorScreenPos(), size{ImGui::GetContentRegionAvail().x, 40 * s};
  const bool hit = ImGui::InvisibleButton(name, size), held = ImGui::IsItemActive();
  const float warm = motion::ease(ImGui::GetID("warm primary"), ImGui::IsItemHovered() ? 1.f : 0.f, 0.12f);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, {p.x + size.x, p.y + size.y}, ImGui::GetColorU32(kAccent, 0.86f + 0.14f * warm), 6 * s);
  if (held) dl->AddRectFilled(p, {p.x + size.x, p.y + size.y}, IM_COL32(0, 0, 0, 30), 6 * s);
  const float is = 24 * s, wide = ImGui::CalcTextSize(name).x + is + 8 * s, x = p.x + (size.x - wide) / 2;
  // the picture of the tool in white: a ball in patches, and the spark
  const ImU32 white = ImGui::GetColorU32(ImVec4(1, 1, 1, 1));
  const float r = is * 0.36f * (1 + 0.14f * warm), w = 1.5f * s;
  const ImVec2 c{x + is * 0.45f, p.y + size.y / 2 + s};
  dl->AddCircle(c, r, white, 0, w);
  dl->AddBezierQuadratic({c.x - r, c.y}, {c.x, c.y + r * 0.6f}, {c.x + r, c.y}, white, w * 0.8f);
  dl->AddBezierQuadratic({c.x, c.y - r}, {c.x - r * 0.6f, c.y}, {c.x, c.y + r}, white, w * 0.8f);
  const ImVec2 k{c.x + r * 1.25f, c.y - r * 0.95f};
  dl->AddRectFilled({k.x - 4 * s, k.y - 4 * s}, {k.x + 4 * s, k.y + 4 * s}, ImGui::GetColorU32(kAccent, 0.86f + 0.14f * warm));
  dl->AddLine({k.x - 3 * s, k.y}, {k.x + 3 * s, k.y}, white, w), dl->AddLine({k.x, k.y - 3 * s}, {k.x, k.y + 3 * s}, white, w);
  dl->AddText({x + is + 8 * s, p.y + (size.y - ImGui::GetFontSize()) / 2}, ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), name);
  return hit;
}

void tick(ImDrawList* dl, ImVec2 mid, float r, ImU32 ink) {
  dl->PathLineTo({mid.x - r, mid.y});
  dl->PathLineTo({mid.x - r * 0.25f, mid.y + r * 0.7f});
  dl->PathLineTo({mid.x + r, mid.y - r * 0.75f});
  dl->PathStroke(ink, 0, std::max(1.6f, r * 0.38f));
}

}  // namespace

// A stage's row. True while its settings show; they must be closed with endStage().
bool ReversePanel::beginStage(int which, const char* name, const char* icon, const std::string& state, bool done, float s) {
  ImGui::PushID(which);
  const float u = s, h = 34 * u, is = 24 * u;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float wide = ImGui::GetContentRegionAvail().x;
  if (ImGui::InvisibleButton("row", {wide, h})) stageOpen_ = stageOpen_ == which ? -1 : which;
  const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float warm = motion::ease(ImGui::GetID("warm"), hot ? 1.f : 0.f, 0.1f), open = motion::ease(ImGui::GetID("open"), stageOpen_ == which ? 1.f : 0.f, 0.16f);
  if (open > 0.01f) dl->AddRectFilled(p, {p.x + wide, p.y + h}, col(ImGuiCol_Header, open * 0.9f), 5 * u);
  if (warm > 0.01f) dl->AddRectFilled(p, {p.x + wide, p.y + h}, col(ImGuiCol_ButtonHovered, warm * (1 - 0.6f * open)), 5 * u);
  {
    const art::Zoom zoom(motion::dock({p.x + 4 * u + is / 2, p.y + h / 2}, {wide * 0.9f, h}, 0.2f, held));
    drawIcon3d(dl, icon, {p.x + 5 * u, p.y + (h - is) / 2}, is, col(ImGuiCol_Text), kAccent);
  }
  const float ty = p.y + (h - ImGui::GetFontSize()) / 2;
  dl->AddText({p.x + 37 * u, ty}, col(ImGuiCol_Text), name);
  // the arrow turns as the row opens
  const ImVec2 c{p.x + wide - 12 * u, p.y + h / 2};
  const float a = open * 1.5708f, r = 3.6f * u;
  auto at = [&](float x, float y) { return ImVec2{c.x + (x * std::cos(a) - y * std::sin(a)) * r, c.y + (x * std::sin(a) + y * std::cos(a)) * r}; };
  dl->PathLineTo(at(-0.5f, -1)), dl->PathLineTo(at(0.6f, 0)), dl->PathLineTo(at(-0.5f, 1));
  dl->PathStroke(col(ImGuiCol_TextDisabled), 0, 1.6f * u);
  float right = c.x - 10 * u;
  const float shown = motion::ease(ImGui::GetID("done"), done ? 1.f : 0.f, 0.25f);
  if (shown > 0.02f) {
    tick(dl, {right - 6 * u, c.y}, 5 * u * shown, ImGui::GetColorU32(IM_COL32(46, 150, 84, 255), shown));
    right -= 17 * u;
  }
  if (!state.empty()) {
    const float w = nameWidth(state), from = std::max(right - w, p.x + 43 * u + ImGui::CalcTextSize(name).x);
    if (right - from > 20 * u) nameBeside(dl, state, {from, c.y}, right, col(ImGuiCol_TextDisabled));
  }
  if (open < 0.01f) {
    ImGui::PopID();
    return false;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8 * u, 0});
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * std::min(1.f, open * 1.2f));
  ImGui::BeginChild("settings", {0, std::max(1.f, stageHigh_[which] * open)}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
  ImGui::Dummy({0, 1 * u});
  return true;
}

void ReversePanel::endStage(int which, float s) {
  said(which);
  ImGui::Dummy({0, 3 * s});
  stageHigh_[which] = ImGui::GetCursorPosY();
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopID();
}

// What a stage is doing: a bar that moves, for how long already, and the ways to end it.
void ReversePanel::running(float s) {
  std::string now;
  {
    std::lock_guard<std::mutex> g(job_->lock);
    now = job_->progress;
  }
  // once there is a first result, a long job may be told that it will do
  const std::string bettering = reverse::kBettering;
  const bool some = enough_ && now.compare(0, bettering.size(), bettering) == 0;
  if (some) now = now.substr(bettering.size());
  if (!now.empty()) now[0] = char(std::toupper((unsigned char)now[0]));
  const int seconds = int(std::chrono::duration<double>(std::chrono::steady_clock::now() - job_->since).count());
  char clock[16];
  std::snprintf(clock, sizeof clock, "%d:%02d", seconds / 60, seconds % 60);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos(), size{ImGui::GetContentRegionAvail().x, 40 * s};
  const ImVec2 end{p.x + size.x, p.y + size.y};
  dl->AddRectFilled(p, end, col(ImGuiCol_FrameBg), 6 * s);
  // a band of light goes along it, and along the bottom a thinner one
  const float t = float(std::fmod(ImGui::GetTime() * 0.45, 1.0)), w = size.x * 0.45f, x = p.x - w + (size.x + 2 * w) * t;
  dl->PushClipRect(p, end, true);
  const ImU32 none = ImGui::GetColorU32(kAccent, 0), some_ = ImGui::GetColorU32(kAccent, 0.22f), full = ImGui::GetColorU32(kAccent, 0.95f);
  dl->AddRectFilledMultiColor({x - w / 2, p.y}, {x, end.y}, none, some_, some_, none);
  dl->AddRectFilledMultiColor({x, p.y}, {x + w / 2, end.y}, some_, none, none, some_);
  dl->AddRectFilledMultiColor({x - w / 2, end.y - 3 * s}, {x, end.y}, none, full, full, none);
  dl->AddRectFilledMultiColor({x, end.y - 3 * s}, {x + w / 2, end.y}, full, none, none, full);
  dl->PopClipRect();
  const float ty = p.y + (size.y - ImGui::GetFontSize()) / 2;
  dl->AddText({p.x + 10 * s, ty}, col(ImGuiCol_Text), stage_.c_str());
  dl->AddText({end.x - 10 * s - ImGui::CalcTextSize(clock).x, ty}, col(ImGuiCol_TextDisabled), clock);
  ImGui::Dummy(size);
  // two lines are kept free, so that what is below stays where it is
  const float y = ImGui::GetCursorPosY();
  if (some) ImGui::TextUnformatted("A first result is ready.");
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", now.empty() ? "Starting" : now.c_str());
  ImGui::PopStyleColor();
  ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), y + (some ? 3 : 2) * ImGui::GetTextLineHeightWithSpacing()));
  const float wide = some ? (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) : ImGui::GetContentRegionAvail().x;
  if (some) {
    ImGui::BeginDisabled(*enough_ || job_->cancel);
    if (ImGui::Button(*enough_ ? "Finishing..." : "Use the best so far", {wide * 0.64f, 0})) *enough_ = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Ends here and gives you the best result there is by now.");
    ImGui::EndDisabled();
    ImGui::SameLine();
  }
  ImGui::BeginDisabled(job_->cancel);
  if (ImGui::Button(job_->cancel ? "Stopping..." : "Cancel", {-1, 0})) job_->cancel = true;
  ImGui::EndDisabled();
}

// The last surfaces in a few figures, and what to do with them.
void ReversePanel::outcome(float s) {
  if (!headline_.empty() && doc_.get(surfaces_)) {
    const float in = motion::since(ImGui::GetID("outcome"), results_, 0.35f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * in);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {9 * s, 7 * s});
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6 * s);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    ImGui::BeginChild("outcome", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    tick(ImGui::GetWindowDrawList(), {p.x + 6 * s, p.y + ImGui::GetFontSize() / 2}, 5.5f * s * in, IM_COL32(46, 150, 84, 255));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 18 * s);
    ImGui::TextWrapped("%s", headline_.c_str());
    auto line = [&](const std::string& name, const std::string& value) {
      ImGui::TextDisabled("%s", name.c_str());
      ImGui::SameLine(ImGui::GetWindowWidth() - 9 * s - ImGui::CalcTextSize(value.c_str()).x);
      ImGui::TextUnformatted(value.c_str());
    };
    line("Within " + limit_, within_);
    line("Farthest off", farthest_);
    if (!noted_.empty()) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      ImGui::TextWrapped("%s", noted_.c_str());
      ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", detail_.c_str());
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
    const MeshPtr m = mesh();
    if (ImGui::Button("Deviation", {half, 0}) && m) colours(m);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Colours the mesh by how far the surfaces lie from it.");
    ImGui::SameLine();
    if (ImGui::Button("Export STEP...", {-1, 0})) {
      show(surfaces_);
      doc_.selectOnly({surfaces_});
      run_("Export");
    }
  }
  said(-1);
}

// What came of a stage stands with it.
void ReversePanel::said(int which) {
  if (say_.empty() || job_ || saidBy() != which) return;
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", say_.c_str());
  ImGui::PopStyleColor();
}

void ReversePanel::body(float s) {
  const bool busy = job_ != nullptr;
  const MeshPtr m = mesh();
  const float wide = ImGui::GetContentRegionAvail().x;
  followSelection();

  // ---- the mesh it works on
  if (!m) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Select a mesh, and it is taken up here. STL, OBJ and other mesh files come in with Open or Import.");
    ImGui::PopStyleColor();
  } else {
    auto o = doc_.get(mesh_);
    const std::string name = o && !o->name.empty() ? o->name : std::string("Mesh");
    ImGui::TextUnformatted(name.c_str());
    if (estimated_) ImGui::TextDisabled("%s triangles, %s mm", plain(estimate_.triangles).c_str(), number(estimate_.size).c_str());
    else ImGui::TextDisabled("Reading the mesh...");
  }
  ImGui::Spacing();

  const bool ready = m && estimated_ && !busy;
  ImGui::BeginDisabled(!ready);
  const bool turned = automatic("Stay within", "How far the surfaces may lie from the mesh. The other values follow from it.", autoTolerance_, [&] {
    ImGui::InputDouble("##tol", &tolerance_, 0, 0, "%.4g mm");
    if (ImGui::IsItemDeactivatedAfterEdit() && tolerance_ > 0) refresh();
  });
  if (turned) refresh();
  ImGui::EndDisabled();
  ImGui::Spacing();

  if (busy) running(s);
  else {
    ImGui::BeginDisabled(!ready);
    if (primary("Wrap automatically", s)) runAuto();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Runs all the stages below by itself and tries again where something is not right.");
    ImGui::EndDisabled();
    if (ready) {
      const double needs = reverse::memoryFor(estimate_.triangles, autoPatches_ ? estimate_.patches : patches_, autoControl_ ? estimate_.control : control_);
      if (needs > room()) {
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(200, 110, 20, 255));
        ImGui::TextWrapped("Needs about %s MB, more than this computer has to spare (%s MB). Use fewer patches or a larger tolerance.", number(std::ceil(needs / 1e6)).c_str(), number(std::floor(room() / 1e6)).c_str());
        ImGui::PopStyleColor();
      }
    }
    outcome(s);
  }
  ImGui::Dummy({0, 4 * s});
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    nameLine(ImGui::GetWindowDrawList(), "Stage by stage", p.x + wide / 2, p.y, wide, col(ImGuiCol_TextDisabled));
    ImGui::Dummy({0, nameSize() + 2 * s});
  }

  // ---- the stages
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6 * s, 5 * s});
  const float half = (wide - 16 * s - 6 * s) / 2;
  if (beginStage(0, "Mesh doctor", "MeshDoctor", checked_, checked_ == "sound" || checked_ == "repaired", s)) {
    ImGui::BeginDisabled(!ready);
    if (ImGui::Button("Check", {half, 0})) runDoctor(false);
    ImGui::SameLine();
    if (ImGui::Button("Repair", {half, 0})) runDoctor(true);
    ImGui::EndDisabled();
    endStage(0, s);
  }
  if (beginStage(1, "Contours", "DetectContours", contours_, !contours_.empty(), s)) {
    slider("Sharp above", "An edge counts as sharp when the form turns more than this over it.", foldAngle_, 5, 90, "%.0f deg");
    slider("Crest lines", "How many of the softer ridges are drawn too.", sensitivity_, 0, 1, "%.2f");
    ImGui::BeginDisabled(!ready);
    if (ImGui::Button("Find contours", {-1, 0})) runContours();
    ImGui::EndDisabled();
    endStage(1, s);
  }
  const MeshPtr net = network();
  if (beginStage(2, "Patches", "ConstructPatches", net ? plain(net->f.size()) : "", net != nullptr, s)) {
    automatic("Patches", "How many four-sided patches to lay.", autoPatches_, [&] {
      if (autoPatches_) patches_ = estimate_.patches;
      ImGui::InputInt("##v", &patches_, 0, 0);
      patches_ = std::max(patches_, 6);
    });
    slider("Smaller in bends", "0: all patches of one size, the smoothest flow.\n1: small ones in tight places, large ones where it is flat.", follow_, 0, 1, "%.2f");
    most("Most", "The automatic way adds patches where the form asks for them, up to this many.\nLeave it at 0 for no limit.", mostPatches_, 6);
    ImGui::BeginDisabled(!ready);
    if (ImGui::Button("Make patches", {-1, 0})) runPatches();
    ImGui::EndDisabled();
    endStage(2, s);
  }
  const bool gridded = doc_.get(gridId_) != nullptr;
  if (beginStage(3, "Grids", "ConstructGrids", gridded ? grids_ : "", gridded, s)) {
    automatic("Lines", "Grid lines along each side of a patch.", autoGrid_, [&] {
      if (autoGrid_) grid_ = estimate_.resolution;
      ImGui::InputInt("##v", &grid_, 0, 0);
      grid_ = std::max(grid_, 2);
    });
    ImGui::BeginDisabled(!ready || !net);
    if (ImGui::Button("Make grids", {-1, 0})) runGrids();
    ImGui::EndDisabled();
    if (!net && say_ != "Make patches first.") ImGui::TextDisabled("Make patches first.");
    endStage(3, s);
  }
  const bool made = doc_.get(surfaces_) != nullptr;
  if (beginStage(4, "Surfaces", "FitSurfaces", made ? surfaced_ : "", made, s)) {
    label("Detail", "Adaptive gives finer control only where the mesh asks for it.");
    const char* ways[] = {"Adaptive", "The same everywhere"};
    ImGui::Combo("##method", &method_, ways, 2);
    automatic("Points", "Control points along each side of a patch. Adaptive starts here.", autoControl_, [&] {
      if (autoControl_) control_ = estimate_.control;
      ImGui::InputInt("##v", &control_, 0, 0);
      control_ = std::max(control_, 4);
    });
    ImGui::BeginDisabled(method_ != 0);
    most("Most points", "How fine a patch may become, in control points along a side.\nLeave it at 0 for no limit.", mostControl_, 4);
    ImGui::EndDisabled();
    slider("Stray points", "This share of the mesh's points may lie beyond the tolerance and is not chased.", outliers_, 0, 5, "%.1f %%");
    slider("Tension", "More keeps the surfaces calmer, less follows the mesh more closely.", tension_, 0.05f, 4, "%.2f", ImGuiSliderFlags_Logarithmic);
    label("Borders", "How neighbouring patches meet.");
    const char* meets[] = {"Smooth (G1)", "Touching (G0)"};
    ImGui::Combo("##borders", &continuity_, meets, 2);
    ImGui::Checkbox("Join into few surfaces", &join_);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Patches that run on into each other become one surface. The form stays exactly the same.");
    ImGui::BeginDisabled(!ready || !net);
    if (ImGui::Button("Fit surfaces", {-1, 0})) runFit();
    ImGui::EndDisabled();
    if (!net && say_ != "Make patches first.") ImGui::TextDisabled("Make patches first.");
    endStage(4, s);
  }
  ImGui::PopStyleVar();
}

void ReversePanel::side(ImVec2 pos, ImVec2 size, float s, int set) {
  docked_ = ImGui::GetFrameCount();
  ImGui::SetCursorScreenPos(pos);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {9 * s, 6 * s});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6 * s, 4 * s});
  int way = 1;
  const float in = motion::since(ImGui::GetID("side set"), set, 0.22f, &way);
  ImGui::BeginChild("##wrap", size, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoBackground);
  {
    const motion::Shift shift(ImGui::GetWindowDrawList());
    body(s);
    shift.end({-(1 - in) * 40 * s, 0}, in);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
}

}  // namespace ak::app
