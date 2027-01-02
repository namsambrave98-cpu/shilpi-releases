#include "nesting_screen.hpp"

#include "../file_dialog.hpp"
#include "ui.hpp"

#include <akriti/draft/file.hpp>
#include <akriti/draft/files.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <new>

namespace ak::app {

namespace nj = draft::nesting;

namespace {

constexpr ImU32 kSheetFill = IM_COL32(231, 238, 247, 255), kSheetEdge = IM_COL32(64, 128, 214, 255), kPartFill = IM_COL32(222, 92, 72, 255),
                kPartEdge = IM_COL32(110, 24, 12, 255), kMark = IM_COL32(40, 40, 40, 200);
const char* kRotations[] = {"0", "180", "90", "Any"};
int rotationIndex(int r) { return r < 0 ? 3 : r == 0 ? 0 : r == 180 ? 1 : 2; }
int rotationValue(int i) { return i == 3 ? -1 : i == 0 ? 0 : i == 1 ? 180 : 90; }

std::string num(double v, int places = 2) {
  char b[64];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  std::string s = b;
  if (s.find('.') != std::string::npos) {
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
  }
  return s;
}
std::string clock(double seconds) {
  const int s = static_cast<int>(seconds + 0.5);
  char b[32];
  std::snprintf(b, sizeof b, "%02d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  return b;
}
std::string stemOf(const std::string& path) {
  const auto a = path.find_last_of("/\\");
  std::string s = a == std::string::npos ? path : path.substr(a + 1);
  const auto dot = s.find_last_of('.');
  return dot == std::string::npos ? s : s.substr(0, dot);
}
std::string withEnding(const std::string& path, const std::string& ext) {
  const auto slash = path.find_last_of("/\\");
  const auto dot = path.find_last_of('.');
  if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) return path;
  return path + "." + ext;
}
// A file name that no system refuses.
std::string safeName(std::string s) {
  for (char& c : s)
    if (static_cast<unsigned char>(c) < 32 || std::string("<>:\"/\\|?*").find(c) != std::string::npos) c = '_';
  return s.empty() ? "part" : s;
}
std::string today() {
  const std::time_t t = std::time(nullptr);
  char b[64];
  std::strftime(b, sizeof b, "%d %b %Y, %H:%M", std::localtime(&t));
  return b;
}
bool better(const nj::Layout& a, const nj::Layout& b) {
  if (a.placed != b.placed) return a.placed > b.placed;
  if (std::fabs(a.sheetArea - b.sheetArea) > 1) return a.sheetArea < b.sheetArea;
  return a.seconds > b.seconds;
}
// The points of a loop on screen. Points closer than half a pixel to the last are left out.
std::vector<ImVec2> screenLoop(const nest::Poly& p, const draft::Xform& m, ImVec2 origin, double k) {
  std::vector<ImVec2> out;
  out.reserve(p.size());
  for (nest::V v : p) {
    const draft::P2 w = m(draft::P2{v.x, v.y});
    const ImVec2 s{origin.x + static_cast<float>(w.x * k), origin.y - static_cast<float>(w.y * k)};
    if (out.empty() || std::fabs(out.back().x - s.x) + std::fabs(out.back().y - s.y) > 0.6f) out.push_back(s);
  }
  // ImGui fills a hollow shape rightly only when it goes clockwise on screen.
  double turn = 0;
  for (std::size_t i = 0; i < out.size(); ++i) {
    const ImVec2 a = out[i], b = out[(i + 1) % out.size()];
    turn += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
  }
  if (turn < 0) std::reverse(out.begin(), out.end());
  return out;
}
void drawPart(ImDrawList* dl, const nj::Part& p, const draft::Xform& m, ImVec2 origin, double k, bool marks) {
  auto outline = screenLoop(p.outline, m, origin, k);
  if (outline.size() >= 3) {
    dl->AddConcavePolyFilled(outline.data(), static_cast<int>(outline.size()), kPartFill);
    dl->AddPolyline(outline.data(), static_cast<int>(outline.size()), kPartEdge, ImDrawFlags_Closed, 1.0f);
  }
  for (const auto& h : p.holes) {
    auto hole = screenLoop(h, m, origin, k);
    if (hole.size() < 3) continue;
    dl->AddConcavePolyFilled(hole.data(), static_cast<int>(hole.size()), kSheetFill);
    dl->AddPolyline(hole.data(), static_cast<int>(hole.size()), kPartEdge, ImDrawFlags_Closed, 1.0f);
  }
  if (!marks) return;
  for (const auto& e : p.objects) {                            // open lines and names riding on the part
    if (e.type == draft::EType::Text || e.type == draft::EType::MText) {
      const draft::P2 at = m(e.p());
      const float h = static_cast<float>(e.height * k);
      if (h >= 7) dl->AddText(ImGui::GetFont(), std::min(h, 40.0f), {origin.x + static_cast<float>(at.x * k), origin.y - static_cast<float>(at.y * k) - h}, kMark, e.text.c_str());
    } else if (e.type == draft::EType::Line && e.v.size() > 1) {
      const draft::P2 a = m(e.p(0)), b = m(e.p(1));
      dl->AddLine({origin.x + static_cast<float>(a.x * k), origin.y - static_cast<float>(a.y * k)}, {origin.x + static_cast<float>(b.x * k), origin.y - static_cast<float>(b.y * k)}, kMark);
    } else if (e.type == draft::EType::Polyline && !e.closed && e.v.size() > 1) {
      for (std::size_t i = 0; i + 1 < e.v.size(); ++i) {
        const draft::P2 a = m(e.p(i)), b = m(e.p(i + 1));
        dl->AddLine({origin.x + static_cast<float>(a.x * k), origin.y - static_cast<float>(a.y * k)}, {origin.x + static_cast<float>(b.x * k), origin.y - static_cast<float>(b.y * k)}, kMark);
      }
    }
  }
}
bool tickTable(const char* id, int columns, ImVec2 size) {
  return ImGui::BeginTable(id, columns, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable, size);
}
void header(std::initializer_list<std::pair<const char*, float>> columns) {
  ImGui::TableSetupScrollFreeze(0, 1);
  const float k = ImGui::GetFontSize() / 15.0f;
  for (const auto& [name, width] : columns)
    ImGui::TableSetupColumn(name, width > 0 ? ImGuiTableColumnFlags_WidthFixed : ImGuiTableColumnFlags_WidthStretch, width > 0 ? width * k : 1.0f);
  ImGui::TableHeadersRow();
}
void cell(const std::string& s) {
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(s.c_str());
}

}  // namespace

NestingScreen::~NestingScreen() {
  if (run_) {
    run_->stop = true;
    if (run_->thread.joinable()) run_->thread.join();
  }
}

void NestingScreen::show() {
  open_ = true;
  message_.clear();
  if (job_.sheets.empty()) job_.sheets.push_back({"2440x1220", 2440, 1220, 100});
  if (!host_.selected().empty()) importDrawing();
}

void NestingScreen::changed() {
  unsaved_ = true;
  if (!run_ && !results_.empty()) {
    results_.clear();
    graph_.clear();
    message_ = "The job has changed: press Start to nest it again.";
  }
}

// ---- bent parts cut in two ----------------------------------------------------------------------------
bool NestingScreen::splitBent() {
  nj::SplitOptions o = split_;
  if (splitSelected_) o.only = parts_;
  std::vector<nj::Part> before = job_.parts;
  const std::vector<nj::BentSplit> got = nj::splitBent(job_, o);
  if (got.empty()) return false;
  for (std::size_t i = 0; i + 1 < got.size(); i += 2)
    for (nj::Part& p : before)
      if (p.name == got[i].from) {
        joined_.push_back({std::move(p), got[i].name, got[i + 1].name});
        p.name.clear();                         // the next one of the same name has pieces of its own
        break;
      }
  parts_.clear();
  changed();
  message_ = std::to_string(got.size() / 2) + (got.size() == 2 ? " part is" : " parts are") + " cut in two. Join Again puts them back.";
  return true;
}
// Those whose two pieces are both still in the job.
void NestingScreen::joinAgain() {
  auto at = [&](const std::string& name) {
    return std::find_if(job_.parts.begin(), job_.parts.end(), [&](const nj::Part& p) { return p.name == name; });
  };
  while (!joined_.empty()) {
    Joined j = std::move(joined_.back());
    joined_.pop_back();
    const auto a = at(j.a), b = at(j.b);
    if (a == job_.parts.end() || b == job_.parts.end()) continue;
    j.whole.quantity = std::max(a->quantity, b->quantity);
    *a = std::move(j.whole);
    job_.parts.erase(b);
  }
  parts_.clear();
  changed();
}

// ---- running ----------------------------------------------------------------------------------------
void NestingScreen::start() {
  if (run_) return;
  message_ = nj::cannotRun(job_);
  if (!message_.empty()) return;
  ran_ = job_;
  results_.clear();
  graph_.clear();
  result_ = nest_ = 0;
  ranSeconds_ = 0;
  run_ = std::make_unique<Run>();
  run_->began = ImGui::GetTime();
  Run* r = run_.get();
  r->thread = std::thread([r, job = ran_] {
    try {
      auto last = nj::run(
          job, &r->stop,
          [r](const nj::Layout& l) {
            std::lock_guard<std::mutex> g(r->lock);
            r->fresh.push_back(l);
          },
          [r](double done) { r->progress = done; });
      std::lock_guard<std::mutex> g(r->lock);
      r->fresh.push_back(std::move(last));
    } catch (const std::bad_alloc&) {
      std::lock_guard<std::mutex> g(r->lock);
      r->failed = "there was not enough memory. The layouts found so far are kept.";
    } catch (const std::exception& e) {
      std::lock_guard<std::mutex> g(r->lock);
      r->failed = e.what();
    } catch (...) {
      std::lock_guard<std::mutex> g(r->lock);
      r->failed = "an error of no known kind.";
    }
    r->done = true;
  });
}

void NestingScreen::stop() {
  if (run_) run_->stop = true;
}

void NestingScreen::collect() {
  if (!run_) return;
  const bool done = run_->done;                 // read first: whatever it left is then taken below
  std::vector<nj::Layout> fresh;
  {
    std::lock_guard<std::mutex> g(run_->lock);
    fresh.swap(run_->fresh);
  }
  ranSeconds_ = ImGui::GetTime() - run_->began;
  for (auto& l : fresh) {
    if (!results_.empty() && results_.front().placed == l.placed && std::fabs(results_.front().sheetArea - l.sheetArea) <= 1 &&
        std::fabs(results_.front().util - l.util) < 1e-6)
      continue;                                  // the same again
    graph_.push_back({l.seconds, l.util});
    const std::string keep = results_.empty() || autoBest_ ? "" : num(results_[result_].seconds, 6);
    results_.push_back(std::move(l));
    std::stable_sort(results_.begin(), results_.end(), better);
    if (results_.size() > 40) results_.pop_back();
    result_ = 0;
    if (!keep.empty())
      for (std::size_t i = 0; i < results_.size(); ++i)
        if (num(results_[i].seconds, 6) == keep) result_ = static_cast<int>(i);
    if (autoBest_) nest_ = 0;
  }
  if (done) {
    run_->thread.join();
    message_ = run_->failed.empty() ? "" : "Nesting failed: " + run_->failed;
    if (message_.empty() && !results_.empty()) {
      const nj::Layout& best = results_.front();
      message_ = std::to_string(best.placed) + " of " + std::to_string(best.wanted) + " pieces on " + std::to_string(best.sheets.size()) +
                 (best.sheets.size() == 1 ? " sheet, " : " sheets, ") + num(100 * best.util, 1) + "% used (the last sheet counted as far as it is filled).";
      const int bad = nj::clashes(ran_, best);
      message_ += bad ? " " + std::to_string(bad) + " places are too close: check before cutting." : " Checked: no overlaps.";
      host_.print("Nesting: " + message_);
    } else if (message_.empty()) {
      message_ = "Nothing could be placed on these sheets.";
    }
    run_.reset();
  }
}

const nj::Layout* NestingScreen::layout() const {
  return result_ >= 0 && result_ < static_cast<int>(results_.size()) ? &results_[result_] : nullptr;
}

// ---- the frame --------------------------------------------------------------------------------------
bool NestingScreen::button(const char* label, bool enabled, const char* tip) {
  ImGui::BeginDisabled(!enabled);
  const bool hit = ImGui::Button(label);
  ImGui::EndDisabled();
  if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tip);
  ImGui::SameLine();
  return hit;
}
void NestingScreen::group(const char* title) {
  ImGui::BeginGroup();
  ImGui::AlignTextToFramePadding();
  ImGui::TextDisabled("%s", title);
}
void NestingScreen::endGroup() {
  ImGui::NewLine();
  ImGui::EndGroup();
  ImGui::SameLine(0, 22 * k_);
}

void NestingScreen::frame(ImVec2 pos, ImVec2 size, float scale) {
  if (!open_) return;
  k_ = scale;
  collect();
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(36, 41, 49, 255));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  ImGui::Begin("##nesting", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
  const std::string title = (path_.empty() ? std::string("untitled") : stemOf(path_)) + (unsaved_ ? " *" : "") + "  -  Nesting";
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(title.c_str());
  ImGui::SameLine(size.x - 150 * k_);
  if (ImGui::Button("Back to drawing", {140 * k_, 0})) open_ = false;
  const char* tabs[] = {"File", "Parts", "Sheets", "Nesting", "Export"};
  for (int i = 0; i < 5; ++i) {
    ImGui::PushStyleColor(ImGuiCol_Button, i == tab_ ? IM_COL32(52, 98, 160, 255) : IM_COL32(48, 54, 63, 255));
    if (ImGui::Button(tabs[i], {88 * k_, 0})) tab_ = i;
    ImGui::PopStyleColor();
    ImGui::SameLine();
  }
  ImGui::NewLine();
  ImGui::Separator();
  ribbon(2 * ImGui::GetFrameHeightWithSpacing() + 8 * k_);   // a title and a row of buttons, whole
  ImGui::Separator();
  const float status = ImGui::GetFrameHeight() + 4 * k_;
  ImVec2 body = ImGui::GetContentRegionAvail();
  body.y -= status;
  ImGui::BeginChild("##body", body);
  if (tab_ == 0) filePage(body);
  else if (tab_ == 1) partsPage(body);
  else if (tab_ == 2) sheetsPage(body);
  else if (tab_ == 3) nestingPage(body);
  else exportPage(body);
  ImGui::EndChild();
  ImGui::Separator();
  ImGui::TextUnformatted(run_ ? "Looking for improvements..." : message_.c_str());
  dialogs();
  ImGui::End();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  if (imp_.open) importer(pos, size);
}

void NestingScreen::ribbon(float height) {
  ImGui::BeginChild("##ribbon", {0, height}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
  const bool idle = !run_, some = !parts_.empty();
  if (tab_ == 0) {
    group("Job");
    const bool losing = unsaved_ && !job_.parts.empty();
    if (button("New", idle)) losing ? void(ask_ = "New Job") : newJob();
    if (button("Open...", idle)) losing ? void(ask_ = "Open Job") : openJob();
    if (button("Save")) saveJob(false);
    if (button("Save As...")) saveJob(true);
    endGroup();
  } else if (tab_ == 1) {
    group("View");
    if (button(detailed_ ? "Switch To Standard Grid" : "Switch To Detailed Grid")) detailed_ = !detailed_;
    endGroup();
    group("Import Parts");
    if (button("From Drawing", idle, "The selected objects, or the whole drawing")) importDrawing();
    if (button("DXF/DWG", idle)) importFiles(false);
    if (button("CSV", idle, "Type, Name, Quantity, Rotation, Tilt, CanMirror, Priority, IsSheet, Value1, Value2")) importCsv();
    if (button("Shapes", idle)) name_[0] = 0, ask_ = "Standard Parts";
    endGroup();
    group("Edit Selected Parts");
    if (button("Edit Quantity", idle && some)) number_ = job_.parts[*parts_.begin()].quantity, ask_ = "Quantity Edit";
    if (button("Remove", idle && some)) {
      for (auto i = parts_.rbegin(); i != parts_.rend(); ++i) job_.parts.erase(job_.parts.begin() + *i);
      parts_.clear();
      changed();
    }
    if (button("Clone", idle && some)) {
      std::vector<nj::Part> copies;
      for (int i : parts_) copies.push_back(job_.parts[i]), copies.back().name = freeName(job_.parts[i].name + " copy");
      for (auto& p : copies) job_.parts.push_back(std::move(p));
      changed();
    }
    if (button("Rotate/Mirror", idle && some)) value_ = 90, ask_ = "Modify Orientation";
    if (button("Multiply Quantity", idle && some)) number_ = 2, ask_ = "Quantity Multiply";
    if (detailed_ && button("Edit Rotation", idle && some)) number_ = rotationIndex(job_.parts[*parts_.begin()].rotation), ask_ = "Edit Allowed Rotation";
    if (detailed_ && button("Edit Tilt", idle && some)) value_ = job_.parts[*parts_.begin()].tilt, ask_ = "Tilt Edit";
    if (button("Split Bent", idle && !job_.parts.empty(), "Cuts strongly bent strips in two, so that they nest tighter")) splitNote_.clear(), ask_ = "Split Bent Parts";
    if (button("Join Again", idle && !joined_.empty(), "Puts the split parts back as they were")) joinAgain();
    endGroup();
    group("Export");
    if (button("CSV Part Data", !job_.parts.empty())) exportText("Part data", "partdata.csv", "csv", nj::partDataCsv(job_), false);
    if (button("Part DXFs", some, "One DXF file for each selected part")) exportParts();
    endGroup();
  } else if (tab_ == 2) {
    const bool sel = !sheets_.empty() && *sheets_.begin() < static_cast<int>(job_.sheets.size());
    group("Create");
    if (button("Create Sheet", idle)) length_ = 2440, width_ = 1220, quantity_ = 100, ask_ = "Add Sheets";
    if (button("DXF/DWG", idle, "Takes the size of rectangles drawn in a file")) importFiles(true);
    endGroup();
    group("Selected Sheets");
    if (button("Edit Sheet", idle && sel)) {
      editSheet_ = *sheets_.begin();
      const nj::Sheet& s = job_.sheets[editSheet_];
      length_ = s.length, width_ = s.width, quantity_ = s.quantity;
      std::snprintf(name_, sizeof name_, "%s", s.name.c_str());
      ask_ = "Sheet Dimensions";
    }
    if (button("Remove##sheet", idle && sel)) {
      for (auto i = sheets_.rbegin(); i != sheets_.rend(); ++i)
        if (*i < static_cast<int>(job_.sheets.size())) job_.sheets.erase(job_.sheets.begin() + *i);
      sheets_.clear();
      changed();
    }
    endGroup();
  } else if (tab_ == 3) {
    group("Nesting");
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(36, 122, 74, 255));
    if (button("Start", idle)) start();
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Button, run_ ? IM_COL32(176, 46, 40, 255) : IM_COL32(70, 76, 86, 255));
    if (button("Stop", !idle)) stop();
    ImGui::PopStyleColor();
    ImGui::AlignTextToFramePadding();
    const double left = job_.set.fixedRun ? std::max(0.0, job_.set.runSeconds - ranSeconds_) : ranSeconds_;
    ImGui::Text("%s", clock(run_ ? left : job_.set.fixedRun ? job_.set.runSeconds : ranSeconds_).c_str());
    ImGui::SameLine();
    ImGui::BeginDisabled(!idle);
    if (ImGui::Checkbox("Fixed Run", &job_.set.fixedRun)) unsaved_ = true;
    ImGui::SameLine();
    int hours = job_.set.runSeconds / 3600, minutes = job_.set.runSeconds / 60 % 60;
    ImGui::SetNextItemWidth(44 * k_);
    bool set = ImGui::InputInt("h##run", &hours, 0);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(44 * k_);
    set = ImGui::InputInt("m##run", &minutes, 0) || set;
    if (set) job_.set.runSeconds = std::clamp(hours * 3600 + minutes * 60, 10, 24 * 3600), unsaved_ = true;
    ImGui::EndDisabled();
    ImGui::SameLine();
    endGroup();
  } else {
    const bool have = layout() != nullptr;
    group("Drawing");
    if (button("Put Into Drawing", have && !run_, "Draws the sheets and pieces beside what is in the open drawing")) putIntoDrawing();
    endGroup();
    group("Export Nest");
    if (button("DXF/DWG", have && !run_)) ask_ = "Export Nest";
    endGroup();
    group("Reports");
    if (button("Summary Report", have && !run_))
      exportText("Summary report", "summary report.html", "html", nj::reportHtml(ran_, *layout(), false, path_.empty() ? "Nesting job" : stemOf(path_), today()), true);
    if (button("Detailed Report", have && !run_))
      exportText("Detailed report", "detailed report.html", "html", nj::reportHtml(ran_, *layout(), true, path_.empty() ? "Nesting job" : stemOf(path_), today()), true);
    if (button("Report CSV", have && !run_)) exportText("Report table", "report.csv", "csv", nj::summaryCsv(ran_, *layout()), false);
    endGroup();
  }
  ImGui::EndChild();
}

void NestingScreen::filePage(ImVec2) {
  ImGui::TextWrapped("A nesting job holds its parts, sheets and settings. Save keeps it as a .snest file.");
  if (!path_.empty()) ImGui::TextWrapped("%s", path_.c_str());
}

void NestingScreen::preview(const nj::Part& p, ImVec2 at, ImVec2 size, ImDrawList* dl) {
  const double w = std::max(p.width(), 1e-6), h = std::max(p.height(), 1e-6);
  const double k = std::min(size.x / w, size.y / h) * 0.92;
  const ImVec2 origin{at.x + static_cast<float>((size.x - w * k) / 2), at.y + static_cast<float>((size.y + h * k) / 2)};
  drawPart(dl, p, {}, origin, k, size.x > 120 * k_);
}

void NestingScreen::partsPage(ImVec2 size) {
  const float side = std::min(320 * k_, size.x * 0.33f);
  const float footer = ImGui::GetTextLineHeightWithSpacing();
  ImGui::BeginGroup();
  bool toSheets = false;                        // done after the table, which is still walking the rows
  if (tickTable("parts", detailed_ ? 9 : 5, {size.x - side - 8 * k_, size.y - footer - 4 * k_})) {
    if (detailed_)
      header({{"Name", 0}, {"Dim X", 66}, {"Dim Y", 66}, {"Quantity", 72}, {"Allowed Rotation", 112}, {"Tilt", 62}, {"Mirror", 48}, {"Priority", 96}, {"Preview", 80}});
    else header({{"Name", 0}, {"Dim X", 80}, {"Dim Y", 80}, {"Quantity", 80}, {"Preview", 80}});
    const float rowHeight = 34 * k_;
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(job_.parts.size()), rowHeight + 2 * ImGui::GetStyle().CellPadding.y);
    while (clip.Step())
      for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
        ImGui::PushID(i);
        ImGui::TableNextRow(0, rowHeight);
        ImGui::TableNextColumn();
        const ImVec2 at = ImGui::GetCursorPos();
        if (ImGui::Selectable("##row", parts_.count(i) != 0, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, {0, rowHeight})) {
          const ImGuiIO& io = ImGui::GetIO();
          if (io.KeyShift && !parts_.empty()) {
            for (int k = std::min(anchor_, i); k <= std::max(anchor_, i); ++k) parts_.insert(k);
          } else if (io.KeyCtrl) {
            if (!parts_.erase(i)) parts_.insert(i);
            anchor_ = i;
          } else {
            parts_ = {i};
            anchor_ = i;
          }
        }
        if (ImGui::BeginPopupContextItem("part")) {
          if (!parts_.count(i)) parts_ = {i}, anchor_ = i;
          if (ImGui::MenuItem("Import Parts (DXF/DWG)", nullptr, false, !run_)) importFiles(false);
          if (ImGui::MenuItem("Clone Selected", nullptr, false, !run_)) {
            std::vector<nj::Part> copies;
            for (int k : parts_) copies.push_back(job_.parts[k]), copies.back().name = freeName(job_.parts[k].name + " copy");
            for (auto& c : copies) job_.parts.push_back(std::move(c));
            changed();
          }
          if (ImGui::MenuItem("Rotate/Mirror Selected", nullptr, false, !run_)) value_ = 90, ask_ = "Modify Orientation";
          if (ImGui::MenuItem("Delete Selected", nullptr, false, !run_)) ask_ = "Delete Parts";
          if (ImGui::MenuItem("Use as Sheet", nullptr, false, !run_)) toSheets = true;
          ImGui::EndPopup();
        }
        nj::Part& q = job_.parts[i];            // again: cloning moves the parts in memory
        ImGui::SetCursorPos(at);
        ImGui::TextUnformatted(q.name.c_str());
        cell(num(q.width(), 1));
        cell(num(q.height(), 1));
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(62 * k_);
        ImGui::BeginDisabled(run_ != nullptr);
        if (ImGui::InputInt("##q", &q.quantity, 0)) q.quantity = std::clamp(q.quantity, 0, 100000), changed();
        if (detailed_) {
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(70 * k_);
          int r = rotationIndex(q.rotation);
          if (ImGui::Combo("##r", &r, kRotations, 4)) q.rotation = rotationValue(r), changed();
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(54 * k_);
          if (ImGui::InputDouble("##t", &q.tilt, 0, 0, "%.1f")) q.tilt = std::clamp(q.tilt, 0.0, 45.0), changed();
          ImGui::TableNextColumn();
          if (ImGui::Checkbox("##m", &q.mirror)) changed();
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(88 * k_);
          if (ImGui::Combo("##p", &q.priority, nj::kPriorityNames, 5)) changed();
        }
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        const ImVec2 s = ImGui::GetCursorScreenPos();
        ImGui::Dummy({70 * k_, rowHeight});
        preview(q, s, {70 * k_, rowHeight}, ImGui::GetWindowDrawList());
        ImGui::PopID();
      }
    ImGui::EndTable();
  }
  if (toSheets) {
    for (int k : parts_) job_.sheets.push_back({job_.parts[k].name, job_.parts[k].width(), job_.parts[k].height(), job_.parts[k].quantity});
    for (auto k = parts_.rbegin(); k != parts_.rend(); ++k) job_.parts.erase(job_.parts.begin() + *k);
    parts_.clear();
    changed();
  }
  ImGui::Text("Unique Parts = %d      Total for Nesting = %d", static_cast<int>(job_.parts.size()), job_.totalQuantity());
  ImGui::EndGroup();
  ImGui::SameLine();
  ImGui::BeginGroup();
  const ImVec2 at = ImGui::GetCursorScreenPos(), box{side, std::min(side * 0.8f, size.y * 0.5f)};
  ImGui::Dummy(box);
  ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + box.x, at.y + box.y}, kSheetFill, 4 * k_);
  if (!parts_.empty() && *parts_.begin() < static_cast<int>(job_.parts.size())) preview(job_.parts[*parts_.begin()], at, box, ImGui::GetWindowDrawList());
  if (ImGui::BeginTable("stats", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg, {side, 0})) {
    ImGui::TableSetupColumn("Statistic", ImGuiTableColumnFlags_WidthFixed, 118 * k_);
    for (const char* n : {"Selected", "Unique", "Total"}) ImGui::TableSetupColumn(n);
    ImGui::TableHeadersRow();
    double area[3]{}, cut[3]{}, pierce[3]{}, count[3]{};
    for (int i = 0; i < static_cast<int>(job_.parts.size()); ++i) {
      const nj::Part& p = job_.parts[i];
      const double a = p.area(), c = p.cutLength();
      if (parts_.count(i)) count[0] += 1, area[0] += a, cut[0] += c, pierce[0] += p.pierces();
      count[1] += 1, area[1] += a, cut[1] += c, pierce[1] += p.pierces();
      count[2] += p.quantity, area[2] += a * p.quantity, cut[2] += c * p.quantity, pierce[2] += p.pierces() * p.quantity;
    }
    auto line = [&](const char* n, const double* v) {
      ImGui::TableNextRow();
      cell(n);
      for (int i = 0; i < 3; ++i) cell(num(v[i], 0));
    };
    line("Parts", count);
    ImGui::TableNextRow();                      // in square metres: square millimetres do not fit the column
    cell("Area (m2)");
    for (int i = 0; i < 3; ++i) cell(num(area[i] / 1e6, 2));
    line("Cut Distance (mm)", cut);
    line("No of Pierces", pierce);
    ImGui::EndTable();
  }
  ImGui::EndGroup();
}

void NestingScreen::sheetsPage(ImVec2 size) {
  if (tickTable("sheets", 5, {size.x, size.y})) {
    header({{"Name", 0}, {"X Dim", 90}, {"Y Dim", 90}, {"Quantity", 90}, {"Preview", 80}});
    for (int i = 0; i < static_cast<int>(job_.sheets.size()); ++i) {
      nj::Sheet& s = job_.sheets[i];
      ImGui::PushID(i);
      ImGui::TableNextRow(0, 34 * k_);
      ImGui::TableNextColumn();
      const ImVec2 at = ImGui::GetCursorPos();
      if (ImGui::Selectable("##row", sheets_.count(i) != 0, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, {0, 34 * k_})) sheets_ = {i};
      bool removed = false;
      if (ImGui::BeginPopupContextItem("sheet")) {
        sheets_ = {i};
        if (ImGui::MenuItem("Rotate 90\xc2\xb0", nullptr, false, !run_)) std::swap(s.length, s.width), changed();
        if (ImGui::MenuItem("Delete Selected", nullptr, false, !run_)) removed = true;
        if (ImGui::MenuItem("Use as Part", nullptr, false, !run_)) job_.parts.push_back(nj::rectanglePart(s.name, s.length, s.width, s.quantity)), removed = true;
        ImGui::EndPopup();
      }
      ImGui::SetCursorPos(at);
      ImGui::TextUnformatted(s.name.c_str());
      cell(num(s.length));
      cell(num(s.width));
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(70 * k_);
      ImGui::BeginDisabled(run_ != nullptr);
      if (ImGui::InputInt("##q", &s.quantity, 0)) s.quantity = std::clamp(s.quantity, 0, 100000), changed();
      ImGui::EndDisabled();
      ImGui::TableNextColumn();
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float k = std::min(70 * k_ / static_cast<float>(s.length), 30 * k_ / static_cast<float>(s.width));
      ImGui::Dummy({70 * k_, 32 * k_});
      ImGui::GetWindowDrawList()->AddRectFilled(p, {p.x + static_cast<float>(s.length) * k, p.y + static_cast<float>(s.width) * k}, kSheetFill);
      ImGui::GetWindowDrawList()->AddRect(p, {p.x + static_cast<float>(s.length) * k, p.y + static_cast<float>(s.width) * k}, kSheetEdge);
      ImGui::PopID();
      if (removed) {
        job_.sheets.erase(job_.sheets.begin() + i);
        sheets_.clear();
        changed();
        break;
      }
    }
    ImGui::EndTable();
  }
}

void NestingScreen::settingsColumn(ImVec2 size) {
  ImGui::BeginChild("##settings", size, ImGuiChildFlags_Borders);
  ImGui::BeginDisabled(run_ != nullptr);
  nj::Settings& s = job_.set;
  auto length = [&](const char* label, double& v) {
    ImGui::SetNextItemWidth(90 * k_);
    if (ImGui::InputDouble(label, &v, 0, 0, "%.3f")) v = std::clamp(v, 0.0, 10000.0), changed();
  };
  if (!detailed_) {
    ImGui::SeparatorText("Part Rotation (all parts)");
    int r = job_.parts.empty() ? 3 : rotationIndex(job_.parts.front().rotation);
    double tilt = job_.parts.empty() ? 0 : job_.parts.front().tilt;
    bool mirror = !job_.parts.empty() && job_.parts.front().mirror;
    ImGui::SetNextItemWidth(90 * k_);
    if (ImGui::Combo("Rotation", &r, kRotations, 4)) {
      for (auto& p : job_.parts) p.rotation = rotationValue(r);
      changed();
    }
    ImGui::SetNextItemWidth(90 * k_);
    if (ImGui::InputDouble("Tilt (+/-)\xc2\xb0", &tilt, 0, 0, "%.1f")) {
      for (auto& p : job_.parts) p.tilt = std::clamp(tilt, 0.0, 45.0);
      changed();
    }
    if (ImGui::Checkbox("Mirror Allowed", &mirror)) {
      for (auto& p : job_.parts) p.mirror = mirror;
      changed();
    }
  }
  ImGui::SeparatorText("Spacing");
  length("Part Spacing", s.spacing);
  ImGui::SeparatorText("Sheet Edge Spacing");
  if (ImGui::Checkbox("Uniform", &s.uniformEdge)) {
    if (!s.uniformEdge) s.top = s.right = s.bottom = s.left;
    changed();
  }
  if (s.uniformEdge) {
    length("All edges", s.left);
  } else {
    length("Top", s.top);
    length("Left", s.left);
    length("Right", s.right);
    length("Bottom", s.bottom);
  }
  ImGui::SeparatorText("Nesting Mode");
  int mode = static_cast<int>(s.mode);
  ImGui::SetNextItemWidth(130 * k_);
  if (ImGui::Combo("##mode", &mode, nj::kModeNames, 4)) s.mode = static_cast<ak::nest::Mode>(mode), changed();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Ribbons: long curved strips.\nSurfaces: large sheets with curved edges.\nGeneral: everything else.\nAutomatic picks one by the shapes.");
  ImGui::SeparatorText("Nesting Direction");
  const char* directions[] = {"To the left", "To the bottom", "To the right", "To the top"};
  int d = (s.direction / 90) % 4;
  ImGui::SetNextItemWidth(130 * k_);
  if (ImGui::Combo("##direction", &d, directions, 4)) s.direction = d * 90, changed();
  if (ImGui::Checkbox("Small parts inside holes", &s.partInPart)) changed();
  ImGui::EndDisabled();
  ImGui::SeparatorText("Costing");
  ImGui::SetNextItemWidth(90 * k_);
  if (ImGui::InputDouble("Cost per m\xc2\xb2", &s.costPerM2, 0, 0, "%.2f")) s.costPerM2 = std::max(0.0, s.costPerM2), ran_.set.costPerM2 = s.costPerM2, unsaved_ = true;
  if (const nj::Layout* l = layout(); l && s.costPerM2 > 0) {
    double nested = 0;
    for (const auto& sh : l->sheets) nested += sh.length * sh.width / 1e6;
    ImGui::Text("Sheets: %.3f m\xc2\xb2", nested);
    ImGui::Text("Estimated cost: %.0f", nested * s.costPerM2);
  }
  ImGui::EndChild();
}

void NestingScreen::nestingPage(ImVec2 size) {
  const float left = 260 * k_, info = std::min(410 * k_, size.x * 0.36f);
  settingsColumn({left, size.y});
  ImGui::SameLine();
  ImGui::BeginChild("##results", {info, size.y});
  const float third = size.y / 3;
  if (tickTable("results", 7, {info, third})) {
    header({{"Rank", 30}, {"Length", 46}, {"Util (%)", 48}, {"Parts Nested", 0}, {"Sheets", 42}, {"Nests", 36}, {"Time", 40}});
    for (int i = 0; i < static_cast<int>(results_.size()); ++i) {
      const nj::Layout& l = results_[i];
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      if (ImGui::Selectable(std::to_string(i + 1).c_str(), i == result_, ImGuiSelectableFlags_SpanAllColumns)) result_ = i, nest_ = 0, autoBest_ = i == 0;
      cell(num(l.length, 0));
      cell(num(100 * l.util, 2));
      cell(std::to_string(l.placed) + " of " + std::to_string(l.wanted));
      cell(std::to_string(l.sheets.size()));
      cell(std::to_string(nj::nestsOf(l).size()));
      cell(clock(l.seconds).substr(3));
    }
    ImGui::EndTable();
  }
  if (ImGui::Checkbox("Auto-Select Best Result", &autoBest_) && autoBest_) result_ = 0, nest_ = 0;
  ImGui::Checkbox("Show Unique Nests Only", &uniqueOnly_);
  ImGui::BeginChild("##info", {info, third - 2 * ImGui::GetFrameHeightWithSpacing()}, ImGuiChildFlags_Borders);
  if (const nj::Layout* l = layout()) {
    const nj::Job& job = shownJob();
    const auto nests = nj::nestsOf(*l);
    const int count = uniqueOnly_ ? static_cast<int>(nests.size()) : static_cast<int>(l->sheets.size());
    for (int i = 0; i < count; ++i) {
      const int sheet = uniqueOnly_ ? nests[i].first : i;
      const nj::SheetLayout& sh = l->sheets[sheet];
      char label[256];
      std::snprintf(label, sizeof label, "Nest %d (x%d): %s  %.1f%% / %.1f%%, %.0f mm###n%d", i + 1, uniqueOnly_ ? nests[i].times : 1, sh.name.c_str(),
                    100 * sh.util, 100 * sh.utilToEnd, sh.reach, i);
      const bool opened = ImGui::TreeNodeEx(label, (i == nest_ ? ImGuiTreeNodeFlags_Selected : 0) | ImGuiTreeNodeFlags_OpenOnArrow);
      if (ImGui::IsItemClicked()) nest_ = i;
      if (opened) {
        std::map<int, int> qty;
        for (const auto& p : sh.parts) ++qty[p.part];
        for (const auto& [part, n] : qty) ImGui::BulletText("'%s' x %d", job.parts[part].name.c_str(), n);
        ImGui::TreePop();
      }
    }
    for (std::size_t p = 0; p < l->unplaced.size(); ++p)
      if (l->unplaced[p]) ImGui::TextColored({1, 0.6f, 0.4f, 1}, "Not placed: '%s' x %d", job.parts[p].name.c_str(), l->unplaced[p]);
  }
  ImGui::EndChild();
  // Utilisation against time.
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const ImVec2 box{info - 6 * k_, std::max(60 * k_, ImGui::GetContentRegionAvail().y - 4 * k_)};
  ImGui::Dummy(box);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRect(at, {at.x + box.x, at.y + box.y}, IM_COL32(92, 102, 116, 160));
  if (!graph_.empty()) {
    double lo = 1, hi = 0, end = std::max(1.0, ranSeconds_);
    for (const auto& [t, u] : graph_) lo = std::min(lo, u), hi = std::max(hi, u), end = std::max(end, t);
    lo = std::max(0.0, lo - 0.02), hi = std::min(1.0, hi + 0.02);
    auto point = [&](double t, double u) {
      return ImVec2{at.x + static_cast<float>(t / end) * box.x, at.y + box.y - static_cast<float>((u - lo) / std::max(1e-9, hi - lo)) * box.y};
    };
    double best = 0;
    ImVec2 last{};
    for (std::size_t i = 0; i < graph_.size(); ++i) {
      best = std::max(best, graph_[i].second);
      const ImVec2 p = point(graph_[i].first, best);
      if (i) dl->AddLine(last, p, IM_COL32(90, 180, 255, 255), 2 * k_);
      last = p;
    }
    dl->AddLine(last, point(end, best), IM_COL32(90, 180, 255, 255), 2 * k_);
    char label[64];
    std::snprintf(label, sizeof label, "%.1f%% used", 100 * best);
    dl->AddText({at.x + 6 * k_, at.y + 4 * k_}, IM_COL32(222, 227, 233, 255), label);
  } else {
    dl->AddText({at.x + 6 * k_, at.y + 4 * k_}, IM_COL32(150, 158, 170, 255), "Utilisation against time");
  }
  ImGui::EndChild();
  ImGui::SameLine();
  layoutView({size.x - left - info - 16 * k_, size.y});
}

void NestingScreen::layoutView(ImVec2 size) {
  ImGui::BeginChild("##view", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  const nj::Layout* l = layout();
  const nj::Job& job = shownJob();
  const auto nests = l ? nj::nestsOf(*l) : std::vector<nj::Nest>{};
  const int count = l ? (uniqueOnly_ ? static_cast<int>(nests.size()) : static_cast<int>(l->sheets.size())) : 0;
  nest_ = std::clamp(nest_, 0, std::max(0, count - 1));
  ImGui::TextUnformatted("Current Layout");
  if (count > 1) {
    ImGui::SameLine();
    if (ImGui::ArrowButton("##prev", ImGuiDir_Left)) nest_ = (nest_ + count - 1) % count;
    ImGui::SameLine();
    ImGui::Text("Nest %d of %d", nest_ + 1, count);
    ImGui::SameLine();
    if (ImGui::ArrowButton("##next", ImGuiDir_Right)) nest_ = (nest_ + 1) % count;
  }
  const ImVec2 at = ImGui::GetCursorScreenPos(), box = ImGui::GetContentRegionAvail();
  if (box.x < 20 || box.y < 20) {
    ImGui::EndChild();
    return;
  }
  ImGui::InvisibleButton("##canvas", box, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
  const ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsItemActive()) pan_.x += io.MouseDelta.x, pan_.y += io.MouseDelta.y;
  if (ImGui::IsItemHovered() && io.MouseWheel != 0) {
    const float f = std::pow(1.2f, io.MouseWheel), z = std::clamp(zoom_ * f, 0.3f, 60.0f);
    // Keep what is under the pointer where it is.
    const ImVec2 mid{at.x + box.x / 2 + pan_.x, at.y + box.y / 2 + pan_.y};
    pan_.x += (io.MousePos.x - mid.x) * (1 - z / zoom_);
    pan_.y += (io.MousePos.y - mid.y) * (1 - z / zoom_);
    zoom_ = z;
  }
  if (ImGui::BeginPopupContextItem("view")) {
    if (ImGui::MenuItem("Reset View")) zoom_ = 1, pan_ = {0, 0};
    ImGui::EndPopup();
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(at, {at.x + box.x, at.y + box.y}, true);
  dl->AddRectFilled(at, {at.x + box.x, at.y + box.y}, IM_COL32(24, 28, 34, 255));
  // The sheet of the nest shown, or before any result the first sheet of the job.
  const nj::SheetLayout* sh = count ? &l->sheets[uniqueOnly_ ? nests[nest_].first : nest_] : nullptr;
  const double length = sh ? sh->length : job.sheets.empty() ? 2440 : job.sheets.front().length;
  const double width = sh ? sh->width : job.sheets.empty() ? 1220 : job.sheets.front().width;
  const double k = std::min(box.x / length, box.y / width) * 0.94 * zoom_;
  const ImVec2 origin{at.x + box.x / 2 + pan_.x - static_cast<float>(length * k / 2), at.y + box.y / 2 + pan_.y + static_cast<float>(width * k / 2)};
  const ImVec2 top{origin.x, origin.y - static_cast<float>(width * k)}, end{origin.x + static_cast<float>(length * k), origin.y};
  dl->AddRectFilled(top, end, kSheetFill);
  dl->AddRect(top, end, kSheetEdge, 0, 0, 2 * k_);
  if (sh) {
    for (const auto& p : sh->parts) drawPart(dl, job.parts[p.part], p.m, origin, k, job.parts[p.part].width() * k > 60);
    if (uniqueOnly_) {
      const std::string times = "x" + std::to_string(nests[nest_].times);
      dl->AddText(ImGui::GetFont(), 26 * k_, {at.x + box.x - 52 * k_, at.y + 8 * k_}, IM_COL32(255, 210, 90, 255), times.c_str());
    }
  }
  dl->PopClipRect();
  ImGui::EndChild();
}

void NestingScreen::exportPage(ImVec2 size) {
  if (!layout()) {
    ImGui::TextWrapped("Nest the job first (Nesting tab, Start). Then it can be put into the drawing, exported as DXF or DWG, or written up as a report.");
    return;
  }
  layoutView(size);
}

// ---- dialogs --------------------------------------------------------------------------------------------
void NestingScreen::dialogs() {
  if (!ask_.empty()) ImGui::OpenPopup(ask_.c_str()), ask_.clear();
  auto modal = [&](const char* title) {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    return ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
  };
  auto okCancel = [&](const char* ok, bool can = true) {
    ImGui::Separator();
    ImGui::BeginDisabled(!can);
    const bool yes = ImGui::Button(ok, {100 * k_, 0});
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool no = ImGui::Button("Cancel", {100 * k_, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (yes || no) ImGui::CloseCurrentPopup();
    return yes;
  };
  auto wide = [&] { ImGui::SetNextItemWidth(140 * k_); };
  if (modal("Quantity Edit")) {
    wide();
    ImGui::InputInt("Quantity", &number_, 0);
    if (okCancel("OK", number_ >= 0)) {
      for (int i : parts_) job_.parts[i].quantity = std::min(number_, 100000);
      changed();
    }
    ImGui::EndPopup();
  }
  if (modal("Quantity Multiply")) {
    wide();
    ImGui::InputInt("Multiply by", &number_, 0);
    if (okCancel("OK", number_ >= 1 && number_ <= 1000)) {
      for (int i : parts_) job_.parts[i].quantity = static_cast<int>(std::min<long long>(1LL * job_.parts[i].quantity * number_, 100000));
      changed();
    }
    ImGui::EndPopup();
  }
  if (modal("Edit Allowed Rotation")) {
    wide();
    ImGui::Combo("Rotation", &number_, kRotations, 4);
    if (okCancel("OK")) {
      for (int i : parts_) job_.parts[i].rotation = rotationValue(number_);
      changed();
    }
    ImGui::EndPopup();
  }
  if (modal("Tilt Edit")) {
    wide();
    ImGui::InputDouble("Tilt Allowance \xc2\xb0", &value_, 0, 0, "%.1f");
    if (okCancel("OK", value_ >= 0 && value_ <= 45)) {
      for (int i : parts_) job_.parts[i].tilt = value_;
      changed();
    }
    ImGui::EndPopup();
  }
  if (modal("New Job")) {
    ImGui::TextUnformatted("This job has not been saved. Start a new one without saving it?");
    if (okCancel("New Job")) newJob();
    ImGui::EndPopup();
  }
  if (modal("Open Job")) {
    ImGui::TextUnformatted("This job has not been saved. Open another without saving it?");
    if (okCancel("Open")) openJob();
    ImGui::EndPopup();
  }
  if (modal("Delete Parts")) {
    ImGui::Text("Remove %d part(s) from the job?", static_cast<int>(parts_.size()));
    if (okCancel("Remove")) {
      for (auto i = parts_.rbegin(); i != parts_.rend(); ++i) job_.parts.erase(job_.parts.begin() + *i);
      parts_.clear();
      changed();
    }
    ImGui::EndPopup();
  }
  if (modal("Split Bent Parts")) {
    ImGui::TextUnformatted("Strips with tight bends are cut in two where it saves most sheet.\nThe joint is an arrow and a notch. The two parts get a and b after their name.");
    wide();
    ImGui::InputInt("Pieces to cut at most", &split_.most, 0);
    wide();
    ImGui::InputDouble("Shortest piece, along its middle (mm)", &split_.shortest, 0, 0, "%.0f");
    wide();
    ImGui::InputDouble("Leave strips whole that are wider than (mm)", &split_.widest, 0, 0, "%.0f");
    ImGui::BeginDisabled(parts_.empty());
    ImGui::Checkbox("Only the selected parts", &splitSelected_);
    ImGui::EndDisabled();
    if (!splitNote_.empty()) ImGui::TextUnformatted(splitNote_.c_str());
    ImGui::Separator();
    ImGui::BeginDisabled(!(split_.most > 0 && split_.shortest >= 50 && split_.widest >= 0));
    if (ImGui::Button("Split", {100 * k_, 0})) {
      if (splitBent()) ImGui::CloseCurrentPopup();
      else splitNote_ = "No strip here can be cut this way.";
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {100 * k_, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  if (modal("Modify Orientation")) {
    wide();
    ImGui::InputDouble("Rot. Increment \xc2\xb0", &value_, 0, 0, "%.1f");
    double turn = 0;
    int flip = 0;
    if (ImGui::Button("Rotate <----")) turn = value_;
    ImGui::SameLine();
    if (ImGui::Button("Rotate ---->")) turn = -value_;
    if (ImGui::Button("Flip Horizontal")) flip = 1;
    ImGui::SameLine();
    if (ImGui::Button("Flip Vertical")) flip = 2;
    if (turn != 0 || flip) {
      for (int i : parts_) {
        if (turn != 0) nj::turnPart(job_.parts[i], turn);
        if (flip) nj::flipPart(job_.parts[i], flip == 1);
      }
      changed();
    }
    const ImVec2 at = ImGui::GetCursorScreenPos(), box{260 * k_, 180 * k_};
    ImGui::Dummy(box);
    ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + box.x, at.y + box.y}, kSheetFill, 4 * k_);
    if (!parts_.empty() && *parts_.begin() < static_cast<int>(job_.parts.size())) preview(job_.parts[*parts_.begin()], at, box, ImGui::GetWindowDrawList());
    ImGui::Text("%d part(s) selected", static_cast<int>(parts_.size()));
    if (ImGui::Button("OK", {100 * k_, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  if (modal("Standard Parts")) {
    wide();
    const char* shapes[] = {"Rectangle", "Circle", "Ring"};
    double& length_ = shapeX_;
    double& other_ = shapeY_;
    int& number_ = shapeCount_;
    static int shape = 0;
    ImGui::Combo("Shape", &shape, shapes, 3);
    wide();
    ImGui::InputText("Name", name_, sizeof name_);
    wide();
    ImGui::InputDouble(shape == 0 ? "X Dim" : shape == 1 ? "Radius" : "Outer Radius", &length_, 0, 0, "%.2f");
    if (shape != 1) {
      wide();
      ImGui::InputDouble(shape == 0 ? "Y Dim" : "Inner Radius", &other_, 0, 0, "%.2f");
    }
    wide();
    ImGui::InputInt("Quantity", &number_, 0);
    ImGui::Separator();
    const bool can = length_ > 0 && number_ >= 1 && (shape != 0 || other_ > 0) && (shape != 2 || (other_ > 0 && other_ < length_));
    ImGui::BeginDisabled(!can);
    if (ImGui::Button("Save Parts", {110 * k_, 0})) {
      const std::string name = freeName(name_[0] ? name_ : shapes[shape]);
      job_.parts.push_back(shape == 0   ? nj::rectanglePart(name, length_, other_, number_)
                           : shape == 1 ? nj::circlePart(name, length_, number_)
                                        : nj::ringPart(name, length_, other_, number_));
      changed();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {100 * k_, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  if (modal("Add Sheets")) {
    ImGui::TextUnformatted("Choose Standard Sheet Sizes");
    const std::pair<double, double> standard[] = {{2440, 1220}, {3000, 1500}, {2500, 1250}, {3048, 1524}, {4000, 2000}};
    for (const auto& [l, w] : standard) {
      const std::string label = num(l) + " x " + num(w);
      if (ImGui::Button(label.c_str(), {140 * k_, 0})) length_ = l, width_ = w;
    }
    ImGui::SeparatorText("Add a Custom Sheet Size");
    wide();
    ImGui::InputDouble("Length (mm)", &length_, 0, 0, "%.1f");
    wide();
    ImGui::InputDouble("Width (mm)", &width_, 0, 0, "%.1f");
    wide();
    ImGui::InputInt("Quantity", &quantity_, 0);
    if (okCancel("OK", length_ > 0 && width_ > 0 && quantity_ > 0)) {
      job_.sheets.push_back({num(length_) + "x" + num(width_), length_, width_, quantity_});
      changed();
    }
    ImGui::EndPopup();
  }
  if (modal("Sheet Dimensions")) {
    wide();
    ImGui::InputDouble("Length", &length_, 0, 0, "%.1f");
    wide();
    ImGui::InputDouble("Width", &width_, 0, 0, "%.1f");
    wide();
    ImGui::InputText("Sheet Name", name_, sizeof name_);
    if (okCancel("OK", length_ > 0 && width_ > 0) && editSheet_ >= 0 && editSheet_ < static_cast<int>(job_.sheets.size())) {
      // A name that only says the size follows the size; one's own name stays.
      const auto& was = job_.sheets[editSheet_];
      const bool sized = !name_[0] || name_ == num(was.length) + "x" + num(was.width);
      job_.sheets[editSheet_] = {sized ? num(length_) + "x" + num(width_) : name_, length_, width_, quantity_};
      changed();
    }
    ImGui::EndPopup();
  }
  if (modal("Export Nest")) {
    ImGui::Checkbox("Parts on Single Layer", &out_.singleLayer);
    ImGui::BeginDisabled(!out_.singleLayer);
    wide();
    ImGui::InputText("Parts Layer Name", &out_.partsLayer);
    ImGui::EndDisabled();
    const char* turns[] = {"0\xc2\xb0", "90\xc2\xb0", "180\xc2\xb0", "270\xc2\xb0"};
    int t = out_.orientation / 90 % 4;
    wide();
    if (ImGui::Combo("Nest Orientation", &t, turns, 4)) out_.orientation = t * 90;
    ImGui::Checkbox("Add Part Labels", &out_.labels);
    ImGui::Checkbox("Add Nest Statistics", &out_.statistics);
    ImGui::Checkbox("Output Sheets", &out_.sheetOutlines);
    wide();
    ImGui::InputText("Sheet Layer Name", &out_.sheetLayer);
    if (ImGui::RadioButton("Output to Single File", !multipleFiles_)) multipleFiles_ = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("Multiple Files", multipleFiles_)) multipleFiles_ = true;
    if (ImGui::RadioButton("DXF", !asDwg_)) asDwg_ = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("DWG", asDwg_)) asDwg_ = true;
    ImGui::TextDisabled("Millimetres. Each part keeps its own layers.");
    if (okCancel("Export")) exportDxf();
    ImGui::EndPopup();
  }
}

// ---- bringing parts in --------------------------------------------------------------------------------
void NestingScreen::importFiles(bool sheets) {
  const std::string p = openFileDialog(sheets ? "Sheets from a drawing" : "Import CAD Files", {{"Drawings", {"dxf", "dwg", "akd"}}});
  if (p.empty()) {
    if (!nativeDialogsAvailable()) message_ = "No file window is available on this system.";
    return;
  }
  imp_ = {};
  imp_.open = true;
  imp_.sheets = sheets;
  addFiles({p});
}

void NestingScreen::addFiles(const std::vector<std::string>& files) {
  for (const auto& f : files) {
    auto db = std::make_unique<draft::MemDb>();
    std::string notes;
    if (!host_.read(f, *db, notes)) {
      message_ = stemOf(f) + " would not open. " + notes;
      continue;
    }
    imp_.files.push_back(f);
    imp_.docs.push_back(std::move(db));
    imp_.notes.push_back(notes);
  }
  const std::vector<nj::LayerInfo> chosen = std::move(imp_.layers);
  imp_.layers.clear();
  for (const auto& db : imp_.docs)
    for (const auto& l : nj::layersOf(*db, db->order())) {
      auto it = std::find_if(imp_.layers.begin(), imp_.layers.end(), [&](const nj::LayerInfo& x) { return x.name == l.name; });
      if (it == imp_.layers.end()) imp_.layers.push_back(l);
      else it->objects += l.objects;
    }
  for (auto& l : imp_.layers)
    for (const auto& c : chosen)
      if (c.name == l.name) l.use = c.use;
  imp_.stale = true;
}

void NestingScreen::importDrawing() {
  imp_ = {};
  imp_.fromDrawing = true;
  imp_.ids = host_.selected();
  imp_.onlySelected = !imp_.ids.empty();
  draft::MemDb& db = host_.drawing();
  if (imp_.ids.empty()) imp_.ids = db.order();
  if (imp_.ids.empty()) {
    message_ = "The drawing is empty.";
    return;
  }
  imp_.open = true;
  imp_.layers = nj::layersOf(db, imp_.ids);
}

void NestingScreen::refreshImport() {
  imp_.stale = false;
  imp_.preview = {};
  imp_.loose = imp_.doubled = 0;
  std::map<std::string, nj::Use> use;
  for (const auto& l : imp_.layers) use[l.name] = l.use;
  auto take = [&](const draft::Db& db, const std::vector<draft::Id>& ids, const std::string& name) {
    const auto got = nj::addParts(imp_.preview, db, ids, use, name, imp_.group);
    imp_.loose += got.loose;
    imp_.doubled += got.doubled;
  };
  if (imp_.fromDrawing) take(host_.drawing(), imp_.ids, stemOf(host_.drawingName()));
  else
    for (std::size_t i = 0; i < imp_.docs.size(); ++i) take(*imp_.docs[i], imp_.docs[i]->order(), stemOf(imp_.files[i]));
  imp_.use.assign(imp_.preview.parts.size(), 1);
  imp_.shown = 0;
}

void NestingScreen::submitImport() {
  if (imp_.sheets) {
    for (std::size_t i = 0; i < imp_.preview.parts.size(); ++i) {
      if (!imp_.use[i]) continue;
      const nj::Part& p = imp_.preview.parts[i];
      job_.sheets.push_back({p.name, p.width(), p.height(), p.quantity > 1 ? p.quantity : 100});
    }
    tab_ = 2;
  } else {
    for (const auto& l : imp_.preview.tables.layers)
      if (!job_.tables.layer(l.name)) job_.tables.layers.push_back(l);
    for (const auto& t : imp_.preview.tables.linetypes) job_.tables.linetypes.push_back(t);
    for (const auto& t : imp_.preview.tables.textStyles)
      if (std::none_of(job_.tables.textStyles.begin(), job_.tables.textStyles.end(), [&](const auto& x) { return x.name == t.name; })) job_.tables.textStyles.push_back(t);
    int pieces = 0;
    for (std::size_t i = 0; i < imp_.preview.parts.size(); ++i)
      if (imp_.use[i]) {
        nj::Part& p = imp_.preview.parts[i];
        p.name = freeName(p.name);
        pieces += p.quantity;
        job_.parts.push_back(std::move(p));
      }
    message_ = std::to_string(pieces) + " pieces added.";
    tab_ = 1;
  }
  changed();
}

void NestingScreen::importer(ImVec2 pos, ImVec2 size) {
  if (imp_.stale) refreshImport();
  ImGui::SetNextWindowPos({pos.x + size.x * 0.04f, pos.y + size.y * 0.04f}, ImGuiCond_Appearing);
  ImGui::SetNextWindowSize({size.x * 0.92f, size.y * 0.9f}, ImGuiCond_Appearing);
  if (imp_.raise) ImGui::SetNextWindowFocus(), imp_.raise = false;   // only once: taking it every frame shuts the lists
  bool keep = true;
  if (ImGui::Begin("CAD File Importer", &keep, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float bottom = ImGui::GetFrameHeightWithSpacing() + 6 * k_;
    ImGui::BeginChild("##left", {300 * k_, room.y - bottom}, ImGuiChildFlags_Borders);
    if (imp_.fromDrawing) {
      ImGui::TextWrapped("From the open drawing: %s", imp_.onlySelected ? "the selected objects" : "everything in it");
    } else {
      if (ImGui::Button("Import Cad Files")) {
        const std::string p = openFileDialog("Import CAD Files", {{"Drawings", {"dxf", "dwg", "akd"}}});
        if (!p.empty()) addFiles({p});
      }
      for (std::size_t i = 0; i < imp_.files.size(); ++i) {
        ImGui::BulletText("%s", stemOf(imp_.files[i]).c_str());
        if (!imp_.notes[i].empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", imp_.notes[i].c_str());
      }
    }
    ImGui::SeparatorText("Layer Assignments");
    ImGui::TextWrapped("Cut: makes part outlines and holes. Attach: travels with the part (etching, names). Ignore: left out.");
    for (auto& l : imp_.layers) {
      ImGui::PushID(l.name.c_str());
      int u = static_cast<int>(l.use);
      const char* uses[] = {"Cut", "Attach", "Ignore"};
      ImGui::SetNextItemWidth(86 * k_);
      if (ImGui::Combo("##use", &u, uses, 3)) l.use = static_cast<nj::Use>(u), imp_.stale = true;
      ImGui::SameLine();
      ImGui::Text("%s (%d)", l.name.c_str(), l.objects);
      ImGui::PopID();
    }
    if (ImGui::Checkbox("Count identical parts together", &imp_.group)) imp_.stale = true;
    ImGui::EndChild();
    ImGui::SameLine();
    const float right = std::min(420 * k_, room.x * 0.4f);
    const ImVec2 at = ImGui::GetCursorScreenPos(), box{room.x - 300 * k_ - right - 16 * k_, room.y - bottom};
    ImGui::Dummy(box);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, {at.x + box.x, at.y + box.y}, kSheetFill, 4 * k_);
    if (imp_.shown >= 0 && imp_.shown < static_cast<int>(imp_.preview.parts.size())) preview(imp_.preview.parts[imp_.shown], at, box, dl);
    else dl->AddText({at.x + 12 * k_, at.y + 12 * k_}, kPartEdge, "No parts found. Set a layer with the outlines to Cut.");
    ImGui::SameLine();
    ImGui::BeginChild("##right", {right, room.y - bottom});
    if (tickTable("grid", 5, {right, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 2})) {
      header({{"Name", 0}, {"X Dim (mm)", 80}, {"Y Dim (mm)", 80}, {"Quantity", 66}, {"Use", 34}});
      ImGuiListClipper clip;
      clip.Begin(static_cast<int>(imp_.preview.parts.size()));
      while (clip.Step())
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
          nj::Part& p = imp_.preview.parts[i];
          ImGui::PushID(i);
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          if (ImGui::Selectable(p.name.c_str(), imp_.shown == i)) imp_.shown = i;
          cell(num(p.width(), 1));
          cell(num(p.height(), 1));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(54 * k_);
          if (ImGui::InputInt("##q", &p.quantity, 0)) p.quantity = std::clamp(p.quantity, 0, 100000);
          ImGui::TableNextColumn();
          bool u = imp_.use[i] != 0;
          if (ImGui::Checkbox("##u", &u)) imp_.use[i] = u;
          ImGui::PopID();
        }
      ImGui::EndTable();
    }
    if (ImGui::Button("Select All")) std::fill(imp_.use.begin(), imp_.use.end(), 1);
    ImGui::SameLine();
    if (ImGui::Button("Deselect All")) std::fill(imp_.use.begin(), imp_.use.end(), 0);
    ImGui::TextWrapped("%d parts found%s%s", static_cast<int>(imp_.preview.parts.size()),
                       imp_.loose ? (", " + std::to_string(imp_.loose) + " objects on no part").c_str() : "",
                       imp_.doubled ? (", " + std::to_string(imp_.doubled) + " outlines drawn twice").c_str() : "");
    ImGui::EndChild();
    const bool any = std::find(imp_.use.begin(), imp_.use.end(), 1) != imp_.use.end();
    ImGui::BeginDisabled(!any || imp_.stale || run_ != nullptr);
    if (ImGui::Button("Submit", {110 * k_, 0})) submitImport(), imp_.open = false;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {110 * k_, 0}) || (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)))
      imp_.open = false;
  }
  ImGui::End();
  if (!keep) imp_.open = false;
}

void NestingScreen::importCsv() {
  const std::string p = openFileDialog("Parts from a table", {{"CSV", {"csv", "txt"}}});
  if (p.empty()) return;
  const auto text = readText(p);
  if (!text) {
    message_ = "The file could not be read.";
    return;
  }
  const auto folder = std::filesystem::path(std::u8string(p.begin(), p.end())).parent_path();
  std::string notes;
  const int before = job_.totalQuantity();
  nj::addCsv(job_, *text, [&](const std::string& name, draft::MemDb& db, std::string& why) {
    std::filesystem::path f(std::u8string(name.begin(), name.end()));
    if (f.is_relative()) f = folder / f;
    const auto u = f.u8string();
    return host_.read(std::string(u.begin(), u.end()), db, why);
  }, notes);
  changed();
  message_ = std::to_string(job_.totalQuantity() - before) + " pieces added. " + notes;
}

std::string NestingScreen::freeName(const std::string& base) const {
  auto taken = [&](const std::string& n) { return std::any_of(job_.parts.begin(), job_.parts.end(), [&](const nj::Part& p) { return p.name == n; }); };
  std::string out = base;
  for (int i = 2; taken(out); ++i) out = base + " " + std::to_string(i);
  return out;
}

// ---- files ------------------------------------------------------------------------------------------------
void NestingScreen::newJob() {
  job_ = {};
  job_.sheets.push_back({"2440x1220", 2440, 1220, 100});
  path_.clear();
  parts_.clear();
  joined_.clear();
  sheets_.clear();
  results_.clear();
  graph_.clear();
  message_.clear();
  unsaved_ = false;
  tab_ = 1;
}

bool NestingScreen::saveJob(bool as) {
  std::string p = path_;
  if (as || p.empty()) p = saveFileDialog("Save the nesting job", {{"Nesting job", {"snest"}}}, "job.snest");
  if (p.empty()) return false;
  p = withEnding(p, "snest");
  if (!writeText(p, nj::writeJob(job_))) {
    message_ = "Could not write " + p;
    return false;
  }
  path_ = p;
  unsaved_ = false;
  message_ = "Saved.";
  return true;
}

void NestingScreen::openJob() {
  const std::string p = openFileDialog("Open a nesting job", {{"Nesting job", {"snest"}}});
  if (p.empty()) return;
  const auto text = readText(p);
  std::string why = "The file could not be read.";
  nj::Job job;
  if (!text || !nj::readJob(*text, job, why)) {
    message_ = why;
    return;
  }
  newJob();
  job_ = std::move(job);
  path_ = p;
  message_ = "Opened.";
}

void NestingScreen::exportText(const std::string& title, const std::string& name, const std::string& ext, const std::string& text, bool openAfter) {
  std::string p = saveFileDialog(title, {{ext == "csv" ? "CSV" : "Web page", {ext}}}, name);
  if (p.empty()) return;
  p = withEnding(p, ext);
  if (!writeText(p, text)) {
    message_ = "Could not write " + p;
    return;
  }
  message_ = "Written: " + p;
  if (openAfter) host_.show(p);
}

void NestingScreen::exportDxf() {
  const nj::Layout* l = layout();
  if (!l) return;
  const std::string ext = asDwg_ ? "dwg" : "dxf";
  std::string p = saveFileDialog("Export Nest", {{asDwg_ ? "DWG" : "DXF", {ext}}}, "nest." + ext);
  if (p.empty()) return;
  p = withEnding(p, ext);
  const auto nests = nj::nestsOf(*l);
  const int files = multipleFiles_ ? static_cast<int>(nests.size()) : 1;
  int written = 0;
  std::string notes;
  for (int i = 0; i < files; ++i) {
    nj::DrawOptions o = out_;
    o.only = multipleFiles_ ? i : -1;
    draft::MemDb db;
    nj::layoutDrawing(ran_, *l, o, db);
    std::string name = p;
    if (multipleFiles_) {
      const nj::SheetLayout& s = l->sheets[nests[i].first];
      name = p.substr(0, p.size() - ext.size() - 1) + " " + std::to_string(i + 1) + " x" + std::to_string(nests[i].times) + " (" + num(s.length) + "x" + num(s.width) + ")." + ext;
    }
    if (draft::writeDrawingFile(name, db, notes)) ++written;
    else break;
  }
  message_ = written == files ? "Exported " + std::to_string(written) + " file(s)." : "Could not write the file. " + notes;
  host_.print("Nesting: " + message_);
}

void NestingScreen::exportParts() {
  const std::string first = saveFileDialog("Export Part(s): choose the folder and a name to start with", {{"DXF", {"dxf"}}}, "part.dxf");
  if (first.empty()) return;
  const std::filesystem::path folder = std::filesystem::path(std::u8string(first.begin(), first.end())).parent_path();
  int written = 0;
  std::string notes;
  std::set<std::string> taken;
  for (int i : parts_) {
    draft::MemDb db;
    nj::partDrawing(job_, i, db);
    const std::string base = safeName(job_.parts[i].name);
    std::string name = base;
    for (int n = 2; !taken.insert(name).second; ++n) name = base + " " + std::to_string(n);
    const std::string file = name + ".dxf";
    const auto full = (folder / std::filesystem::path(std::u8string(file.begin(), file.end()))).u8string();
    if (!draft::writeDrawingFile(std::string(full.begin(), full.end()), db, notes)) break;
    ++written;
  }
  message_ = written == static_cast<int>(parts_.size()) ? "Exported " + std::to_string(written) + " part file(s)." : "Could not write every file. " + notes;
}

void NestingScreen::putIntoDrawing() {
  const nj::Layout* l = layout();
  if (!l) return;
  host_.change("Nest", [&](draft::MemDb& db) {
    draft::Box2 all;
    for (draft::Id i : db.order()) all.add(db.box(i));
    const double mm = nj::unitsPerMm(db.tables());
    const draft::P2 at = all.valid() ? draft::P2{all.hi.x + 500 * mm, all.lo.y} : draft::P2{0, 0};
    nj::DrawOptions o;
    o.statistics = true;
    nj::draw(ran_, *l, o, db, at);
  });
  open_ = false;
}

}  // namespace ak::app
