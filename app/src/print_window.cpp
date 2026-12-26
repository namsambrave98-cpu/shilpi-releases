// The Print window: the one list of sheets (2D, 3D and BIM), layouts or one model view, to a PDF at
// true size, with a preview.
#include "layout_view.hpp"

#include "app.hpp"
#include "draft/ui.hpp"
#include "file_dialog.hpp"
#include "print_dest.hpp"

#include <akriti/ai/bim.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/geometry.hpp>
#include <akriti/link/bim_sheets.hpp>
#include <akriti/pdf_join.hpp>
#include <akriti/render/detail.hpp>

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <chrono>
#include <filesystem>
#include <future>
#include <random>
#include <utility>

namespace ak::app {

void openWithSystem(const std::string& p);              // draft/files.cpp
bool writeText(const std::string& path, const std::string& text);

// The one list: every sheet of the file, ticked and in the order they print.
struct LayoutsUi::SheetList {
  struct Row {
    char from;                       // '2' a 2D sheet, '3' a 3D layout, 'B' a BIM sheet
    std::string key, name;
    LayoutId id = 0;                 // the 3D layout
    std::string sheet;               // the 2D layout's name, or the BIM sheet's id
    bool on = true;
  };
  std::vector<Row> rows;
  std::string shown;                 // the row in the preview
  // BIM sheets come from an engine of their own, without a window, so the BIM screen is left alone.
  struct Read {
    std::unique_ptr<ai::BimEngine> engine;
    std::vector<link::BimSheet> sheets;
  };
  std::shared_ptr<const std::string> model;   // what they were read from
  std::future<Read> reading;
  std::unique_ptr<ai::BimEngine> engine;
  std::vector<link::BimSheet> bim;
  std::string says;                  // why there are no BIM sheets, or that they are on the way

  void release() {                   // the engine is a program of its own: not kept when the window goes
    if (!reading.valid()) engine.reset(), model.reset();
  }
  bool ticked(char from = 0) const {
    return std::any_of(rows.begin(), rows.end(), [&](const Row& r) { return r.on && (!from || r.from == from); });
  }
};

namespace {

const char* kModes[] = {"Wireframe", "Hidden", "Technical", "Shaded", "Ghosted", "Rendered"};
const char* kUnits[] = {"mm", "cm", "m", "inch", "foot"};
const double kMm[] = {1, 10, 1000, 25.4, 304.8};

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string fileName(const std::string& p) { return p.substr(p.find_last_of("/\\") + 1); }
std::string flat(std::string s, char from, char to) {
  std::replace(s.begin(), s.end(), from, to);
  return s;
}
ImU32 im(const Color& c, int a = 255) { return IM_COL32(c.r, c.g, c.b, a); }

bool unitBox(const char* id, int& unit) {
  ImGui::SetNextItemWidth(70 * uiPx());
  return ImGui::Combo(id, &unit, kUnits, 5);
}

}  // namespace

void LayoutsUi::openPrint(LayoutId page) {
  Document& doc = a_.doc_;
  if (!std::exchange(prefsRead_, true) && !a_.printPrefs_.empty()) {
    opt_ = layouts::optionsFrom(flat(a_.printPrefs_, '\x1f', '\n'));
    opt_.onlySelected = false;                       // meant once
    if (opt_.defaultWidth) ownDefault_ = true, defaultWidth_ = *opt_.defaultWidth;
    opt_.defaultWidth.reset();
  }
  if (page) doc.setView({page, 0});
  which_ = doc.view().layout ? 0 : 3;
  // Ctrl+P, not a button on one layout: the list of every sheet, when the file has any.
  if (!list_) list_ = std::make_shared<SheetList>();
  if (!page && (!doc.state().layouts.empty() || doc.bimModel() || !a_.draft_->printSheets(a_.project_).empty())) {
    which_ = 4;
    if (doc.view().layout) list_->shown = "3" + std::to_string(doc.view().layout);
  }
  previewKey_.clear();
  if (which_ == 3) pane_ = a_.maximized_ >= 0 ? a_.maximized_ : App::modelView(a_.activeView_) ? a_.activeView_ : a_.panes_.front().view;
  sheet_.area = layouts::ViewPrint::Area::View;
  print_ = front_ = true;
}

std::vector<LayoutId> LayoutsUi::pagesToPrint() const {
  const Document& doc = a_.doc_;
  std::vector<LayoutId> out;
  if (which_ == 3) return out;
  const auto& all = doc.state().layouts;
  const LayoutId open = doc.view().layout ? doc.view().layout : all.empty() ? 0 : all[0].id;
  for (auto& l : all)
    if (which_ == 1 || (which_ == 2 && chosen_.count(l.id)) || (which_ == 0 && l.id == open)) out.push_back(l.id);
  return out;
}

layouts::PrintOptions LayoutsUi::printOptions() const {
  layouts::PrintOptions o = opt_;
  if (ownDefault_) o.defaultWidth = defaultWidth_;
  if (which_ == 3) o.pane = pane_;
  o.plotStyles = printDestination().plotStyles;
  return o;
}

// The page as large as fits on the chosen paper, lying down or standing up as the page does.
layouts::Page LayoutsUi::onOtherPaper(layouts::Page p) const {
  for (auto& s : layouts::pageSizes())
    if (s.name == otherPaper_) {
      const bool wide = p.width > p.height;
      return layouts::onPaper(p, wide ? s.height : s.width, wide ? s.width : s.height);
    }
  return p;
}

// Settings kept with the file under a name.
void LayoutsUi::printSetups() {
  Document& doc = a_.doc_;
  const auto names = layouts::setups(doc);
  ImGui::SetNextItemWidth(160 * uiPx());
  if (ImGui::BeginCombo("Saved settings", setupName_.empty() ? "-" : setupName_.c_str())) {
    for (auto& n : names)
      if (ImGui::Selectable(n.c_str(), n == setupName_))
        run([&] {
          opt_ = layouts::setup(doc, n), setupName_ = n;
          ownDefault_ = opt_.defaultWidth.has_value();
          if (ownDefault_) defaultWidth_ = *opt_.defaultWidth;
          opt_.defaultWidth.reset();
          printDestination().plotStyles = opt_.plotStyles;
        });
    if (names.empty()) ImGui::TextDisabled("None yet");
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Save as...")) ImGui::OpenPopup("savesetup");
  if (!setupName_.empty() && std::find(names.begin(), names.end(), setupName_) != names.end()) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Delete")) run([&] { layouts::saveSetup(doc, setupName_, nullptr), setupName_.clear(); });
  }
  if (ImGui::BeginPopup("savesetup")) {
    static std::string name;
    if (ImGui::IsWindowAppearing()) name = setupName_, ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("Name", &name, ImGuiInputTextFlags_EnterReturnsTrue);
    if ((ImGui::Button("Save") || enter) && !name.empty()) {
      run([&] {
        layouts::PrintOptions o = opt_;
        if (ownDefault_) o.defaultWidth = defaultWidth_;
        o.plotStyles = printDestination().plotStyles;
        layouts::saveSetup(doc, name, &o), setupName_ = name;
      });
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

layouts::ViewPrint LayoutsUi::viewToPrint() const {
  const ViewPanel& v = a_.views_[std::size_t(pane_)];
  layouts::ViewPrint p = sheet_;
  const double h = std::max(1.f, v.size.y), mm = v.cam.mmPerPixel(h);
  p.viewWidth = v.size.x * mm, p.viewHeight = h * mm;
  render::storeCamera(v.cam, {0, 0, 1, 1}, p.view);
  p.view.title = render::viewName(v.cam.kind);
  p.view.display = displayAs_ ? kModes[displayAs_ - 1] : v.opt.rendered ? "Rendered" : v.opt.xray ? "Ghosted" : v.opt.shaded ? "Shaded" : "Wireframe";
  p.scale = fit_ || onPaper_ <= 0 || inModel_ <= 0 ? 0 : inModel_ * kMm[modelUnit_] / (onPaper_ * kMm[paperUnit_]);
  return p;
}

// Paper, area, scale and place of a model view.
void LayoutsUi::modelOptions() {
  using P = layouts::ViewPrint;
  ImGui::SeparatorText("View");
  ImGui::SetNextItemWidth(150 * uiPx());
  if (ImGui::BeginCombo("View", render::viewName(a_.views_[std::size_t(pane_)].cam.kind))) {
    for (auto& pn : a_.panes_)
      if (const int k = pn.view; ImGui::Selectable((std::string(render::viewName(a_.views_[std::size_t(k)].cam.kind)) + "##v" + std::to_string(k)).c_str(), k == pane_)) {
        if (k != pane_ && sheet_.area == P::Area::Window) sheet_.area = P::Area::View;
        pane_ = k;
      }
    ImGui::EndCombo();
  }
  ImGui::SetNextItemWidth(150 * uiPx());
  if (ImGui::BeginCombo("Display", displayAs_ ? kModes[displayAs_ - 1] : "As on screen")) {
    if (ImGui::Selectable("As on screen", !displayAs_)) displayAs_ = 0;
    for (int k = 0; k < 6; ++k)
      if (ImGui::Selectable(kModes[k], displayAs_ == k + 1)) displayAs_ = k + 1;
    ImGui::EndCombo();
  }
  ImGui::SeparatorText("Paper");
  sizeFields(sheet_.width, sheet_.height);
  sheet_.width = std::clamp(sheet_.width, 10.0, 10000.0), sheet_.height = std::clamp(sheet_.height, 10.0, 10000.0);

  ImGui::SeparatorText("What prints");
  int area = int(sheet_.area);
  if (ImGui::RadioButton("The view", &area, 0)) sheet_.area = P::Area::View;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("What the view shows on screen");
  ImGui::SameLine();
  if (ImGui::RadioButton("Extents", &area, 1)) sheet_.area = P::Area::Extents;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Everything in the model");
  ImGui::SameLine();
  if (ImGui::RadioButton("Window", &area, 2)) {
    if (sheet_.window.width() > 0) sheet_.area = P::Area::Window;
    else picking_ = true;
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Set...")) picking_ = true;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Drag a window in the view");
  if (picking_) {
    // The window steps aside while the area is drawn in the view.
    pickDown_ = false, print_ = false;
    a_.doc_.setView({});
    if (a_.maximized_ >= 0) a_.maximized_ = pane_;
    a_.print("Drag a window around what is to print. Esc keeps it as it was.");
  }

  ImGui::SeparatorText("Scale");
  const bool parallel = !a_.views_[std::size_t(pane_)].cam.perspective();
  ImGui::BeginDisabled(!parallel);
  if (ImGui::RadioButton("Fit to the paper", fit_ || !parallel)) fit_ = true;
  ImGui::SameLine();
  if (ImGui::RadioButton("To scale", !fit_ && parallel)) fit_ = false;
  ImGui::EndDisabled();
  if (!parallel) ImGui::TextDisabled("A perspective has no scale.");
  else if (fit_) {
    try {
      ImGui::TextDisabled("Comes out at 1:%.4g", layouts::printedScale(a_.doc_, viewToPrint(), printOptions()));
    } catch (const std::exception&) {
    }
  } else {
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble("##onpaper", &onPaper_, 0, 0, "%.6g");
    ImGui::SameLine(), unitBox("on paper =", paperUnit_);
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble("##inmodel", &inModel_, 0, 0, "%.6g");
    ImGui::SameLine(), unitBox("in the model", modelUnit_);
    ImGui::SetNextItemWidth(150 * uiPx());
    const double k = inModel_ * kMm[modelUnit_] / std::max(onPaper_ * kMm[paperUnit_], 1e-12);
    char now[40];
    if (k >= 1) std::snprintf(now, sizeof now, "1:%.6g", k);
    else std::snprintf(now, sizeof now, "%.6g:1", 1 / std::max(k, 1e-12));
    if (ImGui::BeginCombo("Scale", now, ImGuiComboFlags_HeightLarge)) {
      for (auto* list : {&layouts::metricScales(), &layouts::imperialScales()}) {
        if (list != &layouts::metricScales()) ImGui::Separator();
        for (auto& x : *list)
          if (ImGui::Selectable(x.name.c_str(), std::abs(k - x.ratio) < 1e-9 * x.ratio))
            onPaper_ = x.ratio >= 1 ? 1 : 1 / x.ratio, inModel_ = x.ratio >= 1 ? x.ratio : 1, paperUnit_ = modelUnit_ = 0;
      }
      ImGui::EndCombo();
    }
  }

  ImGui::SeparatorText("Margins and place, mm");
  auto field = [&](const char* t, double& v) {
    ImGui::SetNextItemWidth(55 * uiPx());
    ImGui::InputDouble(t, &v, 0, 0, "%.5g");
  };
  field("Left", sheet_.left), ImGui::SameLine(130 * uiPx()), field("Right", sheet_.right);
  field("Top", sheet_.top), ImGui::SameLine(130 * uiPx()), field("Bottom", sheet_.bottom);
  for (double* m : {&sheet_.left, &sheet_.right, &sheet_.top, &sheet_.bottom}) *m = std::max(0.0, *m);
  ImGui::Checkbox("Centered", &sheet_.centered);
  if (!sheet_.centered) {
    int c = int(sheet_.corner);
    ImGui::SetNextItemWidth(150 * uiPx());
    if (ImGui::Combo("Offset from", &c, "Lower left\0Lower right\0Upper left\0Upper right\0")) sheet_.corner = P::Corner(c);
    field("X", sheet_.offsetX), ImGui::SameLine(130 * uiPx()), field("Y", sheet_.offsetY);
  }
}

// A window over the view takes the mouse while the area to print is dragged.
void LayoutsUi::pickArea() {
  ViewPanel& v = a_.views_[std::size_t(pane_)];
  auto done = [&] { picking_ = false, print_ = front_ = true; };
  if (ImGui::IsKeyPressed(ImGuiKey_Escape)) return done();
  ImGui::SetNextWindowPos(v.pos);
  ImGui::SetNextWindowSize(v.size);
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##printarea", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  ImGui::InvisibleButton("##drag", {std::max(1.f, v.size.x), std::max(1.f, v.size.y)});
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 lo = v.pos, hi{v.pos.x + v.size.x, v.pos.y + v.size.y};
  ImVec2 m = ImGui::GetIO().MousePos;
  m = {std::clamp(m.x, lo.x, hi.x), std::clamp(m.y, lo.y, hi.y)};
  if (ImGui::IsItemActivated()) pickFrom_ = m, pickDown_ = true;
  if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  if (!pickDown_) dl->AddRect(lo, hi, IM_COL32(230, 120, 30, 255), 0, 0, 3 * uiPx());
  if (pickDown_) {
    const ImVec2 a{std::min(m.x, pickFrom_.x), std::min(m.y, pickFrom_.y)}, b{std::max(m.x, pickFrom_.x), std::max(m.y, pickFrom_.y)};
    // What does not print is dimmed.
    const ImU32 dim = IM_COL32(0, 0, 0, 90);
    dl->AddRectFilled(lo, {hi.x, a.y}, dim), dl->AddRectFilled({lo.x, b.y}, hi, dim);
    dl->AddRectFilled({lo.x, a.y}, {a.x, b.y}, dim), dl->AddRectFilled({b.x, a.y}, {hi.x, b.y}, dim);
    dl->AddRect(a, b, IM_COL32(230, 120, 30, 255), 0, 0, 2 * uiPx());
    if (ImGui::IsItemDeactivated() || !ImGui::IsMouseDown(0)) {
      pickDown_ = false;
      if (b.x - a.x > 4 && b.y - a.y > 4) {
        const double mm = v.cam.mmPerPixel(std::max(1.f, v.size.y)), cx = lo.x + v.size.x / 2, cy = lo.y + v.size.y / 2;
        sheet_.window = {(a.x - cx) * mm, (cy - b.y) * mm, (b.x - cx) * mm, (cy - a.y) * mm};
        sheet_.area = layouts::ViewPrint::Area::Window;
        done();
      }
    }
  }
  ImGui::End();
}

// Brings the list up to date with the file, keeping the ticks and the order.
void LayoutsUi::syncList() {
  SheetList& s = *list_;
  Document& doc = a_.doc_;
  if (const auto model = doc.bimModel(); model != s.model && !s.reading.valid()) {
    s.model = model, s.bim.clear(), s.engine.reset(), s.says.clear();
    if (model && ai::bimEngineFolder().empty())
      s.says = "BIM sheets need the BIM add-on: open the BIM screen to install it.";
    else if (model) {
      s.says = "Reading the BIM sheets...";
      s.reading = std::async(std::launch::async, [model] {
        SheetList::Read r;
        r.engine = ai::BimEngine::start();
        r.engine->sync().load(model.get());
        r.sheets = link::bimSheets(r.engine->sync().engine());
        return r;
      });
    }
  }
  if (s.reading.valid() && s.reading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    try {
      SheetList::Read r = s.reading.get();
      s.engine = std::move(r.engine), s.bim = std::move(r.sheets);
      s.says = s.bim.empty() ? "The BIM model has no sheets yet." : "";
    } catch (const std::exception& e) {
      s.says = std::string("The BIM sheets could not be read: ") + e.what();
    }
  }

  std::vector<SheetList::Row> now;
  for (auto& n : a_.draft_->printSheets(a_.project_)) now.push_back({'2', "2" + n, n, 0, n});
  for (auto& l : doc.state().layouts) now.push_back({'3', "3" + std::to_string(l.id), l.name, l.id, {}});
  for (auto& b : s.bim) now.push_back({'B', "B" + b.id, b.number.empty() ? b.name : b.number + "  " + b.name, 0, b.id});
  std::vector<SheetList::Row> kept;
  for (auto& old : s.rows) {
    const auto it = std::find_if(now.begin(), now.end(), [&](auto& r) { return r.key == old.key; });
    if (it != now.end()) {
      it->on = old.on;
      kept.push_back(*it);
      now.erase(it);
    } else if (old.from == 'B' && s.reading.valid())
      kept.push_back(old);                       // still on its way
  }
  kept.insert(kept.end(), now.begin(), now.end());
  s.rows = std::move(kept);
}

void LayoutsUi::listOptions() {
  SheetList& s = *list_;
  if (ImGui::SmallButton("All"))
    for (auto& r : s.rows) r.on = true;
  ImGui::SameLine();
  if (ImGui::SmallButton("None"))
    for (auto& r : s.rows) r.on = false;
  ImGui::SameLine();
  ImGui::TextDisabled("Tick them, and set the order with the arrows");
  int from = -1, to = -1;
  for (int i = 0; i < int(s.rows.size()); ++i) {
    auto& r = s.rows[std::size_t(i)];
    ImGui::PushID(r.key.c_str());
    ImGui::Checkbox("##on", &r.on);
    ImGui::SameLine();
    if (ImGui::ArrowButton("##up", ImGuiDir_Up) && i > 0) from = i, to = i - 1;
    ImGui::SameLine(0, 2);
    if (ImGui::ArrowButton("##down", ImGuiDir_Down) && i + 1 < int(s.rows.size())) from = i, to = i + 1;
    ImGui::SameLine();
    ImGui::TextDisabled("%s", r.from == '2' ? "2D " : r.from == '3' ? "3D " : "BIM");
    ImGui::SameLine();
    if (ImGui::Selectable((r.name + "##row").c_str(), r.key == s.shown)) s.shown = r.key;
    ImGui::PopID();
  }
  if (from >= 0) std::swap(s.rows[std::size_t(from)], s.rows[std::size_t(to)]);
  if (s.rows.empty()) ImGui::TextDisabled("No sheets yet: make a layout in 2D or 3D, or a sheet in BIM.");
  if (!s.says.empty()) ImGui::TextWrapped("%s", s.says.c_str());
}

// The colour chosen here, for a 2D sheet; "" leaves it to its page setup.
std::string LayoutsUi::draftColours() const {
  return opt_.color == layouts::ColorMode::Grayscale ? "Grey" : opt_.color == layouts::ColorMode::Black ? "Monochrome" : "";
}

void LayoutsUi::listPreview() {
  SheetList& s = *list_;
  if (s.rows.empty()) {
    preview_.reset();
    return;
  }
  auto it = std::find_if(s.rows.begin(), s.rows.end(), [&](auto& r) { return r.key == s.shown; });
  if (it == s.rows.end()) it = s.rows.begin(), s.shown = it->key;
  if (it->from == 'B') {
    preview_.reset(), previewKey_.clear(), printNote_.clear();
    ImGui::TextWrapped("%s", (it->name + "\n\nLapin draws this BIM sheet when it is printed, so there is no preview here.").c_str());
    return;
  }
  layouts::PrintOptions o = printOptions();
  o.dpi = 60;
  const std::string whole = "4|" + it->key + "|" + std::to_string(a_.doc_.changeCounter()) + "|" + layouts::optionsText(o) + "|" + draftColours();
  if (previewKey_ != whole) {
    previewKey_ = whole;
    preview_.reset(), printNote_.clear();
    try {
      if (it->from == '3') preview_ = layouts::draw(a_.doc_, it->id, o);
      else preview_ = a_.draft_->printPage(a_.project_, it->sheet, draftColours());
      printNote_ = layouts::notes({*preview_});
      if (printDestination().cutMarks) preview_ = layouts::withCutMarks(*preview_, printDestination().bleed);
    } catch (const std::exception& e) {
      printNote_ = e.what();
    }
  }
  if (preview_) {
    const ImVec2 room = ImGui::GetContentRegionAvail(), at = ImGui::GetCursorScreenPos();
    const float k = float(std::min(room.x / preview_->width, room.y / preview_->height));
    preview(*preview_, {at.x + (room.x - float(preview_->width) * k) / 2, at.y + (room.y - float(preview_->height) * k) / 2}, k);
  }
}

// The ticked sheets, in the list's order: one print run, or one PDF.
void LayoutsUi::printList(const std::string& base) {
  Document& doc = a_.doc_;
  SheetList& s = *list_;
  PrintDestination& dest = printDestination();
  const auto o = printOptions();
  const bool toPrinter = printer::available() && dest.toPrinter && !s.ticked('B');
  auto saved = [&](const std::string& said) {
    a_.print(said);
    layouts::PrintOptions keep = opt_;
    if (ownDefault_) keep.defaultWidth = defaultWidth_;
    a_.printPrefs_ = flat(layouts::optionsText(keep), '\n', '\x1f');
    a_.savePrefs();
    savePrintDestination();
    print_ = false;
  };
  if (toPrinter) {
    run([&] {
      std::vector<layouts::Page> pages;
      for (auto& r : s.rows)
        if (r.on) pages.push_back(r.from == '3' ? layouts::draw(doc, r.id, o) : a_.draft_->printPage(a_.project_, r.sheet, draftColours()));
      pages = marked(std::move(pages), dest);
      const std::string said = printer::print(pages, base, jobSettings(dest, o.color == layouts::ColorMode::Print || o.color == layouts::ColorMode::Display));
      if (!said.empty()) saved(said);
    });
    return;
  }
  std::string path = saveFileDialog("Save the sheets as one PDF", {{"PDF", {"pdf"}}}, base + ".pdf");
  if (path.empty()) {
    if (!nativeDialogsAvailable()) a_.print("No file window on this system");
    return;
  }
  if (!lower(path).ends_with(".pdf")) path += ".pdf";
  run([&] {
    namespace fs = std::filesystem;
    std::random_device rd;
    const auto folder = (fs::temp_directory_path() / ("shilpi-print-" + std::to_string(rd()))).u8string();
    const link::BimColour bim = o.color == layouts::ColorMode::Grayscale ? link::BimColour::Greys
                                : o.color == layouts::ColorMode::Black ? link::BimColour::Black : link::BimColour::AsSheet;
    std::vector<pdf::Part> parts;
    std::error_code ec;
    for (auto& r : s.rows) {
      if (!r.on) continue;
      if (r.from == 'B') {
        if (!s.engine) throw GeometryError("the BIM sheets are still being read");
        parts.push_back({link::bimSheetPdf(s.engine->sync().engine(), r.sheet, std::string(folder.begin(), folder.end()), bim), r.name});
      } else if (r.from == '3') {
        parts.push_back({layouts::pdf(doc, marked({layouts::draw(doc, r.id, o)}, dest), o), r.name});
      } else {
        std::map<LayerId, std::string> layers;
        layouts::Page p = a_.draft_->printPage(a_.project_, r.sheet, draftColours(), &layers);
        parts.push_back({layouts::pdf(marked({std::move(p)}, dest), layouts::PrintOptions{}, layers), r.name});
      }
    }
    fs::remove_all(fs::path(folder), ec);
    const std::string whole = pdf::join(parts);
    if (!writeText(path, whole)) throw GeometryError("could not write " + path + ". Is it open in another program?");
    saved("Printed " + std::to_string(parts.size()) + (parts.size() == 1 ? " sheet to " : " sheets to ") + path);
    if (openAfter_) openWithSystem(path);
  });
}

// Draws a page as it will print.
void LayoutsUi::preview(const layouts::Page& p, ImVec2 at, float k) { drawPagePreview(ImGui::GetWindowDrawList(), p, at, k); }

void LayoutsUi::doPrint() {
  Document& doc = a_.doc_;
  std::string base = a_.currentPath_.empty() ? (which_ == 3 ? "Model" : "Layouts") : fileName(a_.currentPath_);
  base = base.substr(0, base.rfind('.'));
  if (which_ == 4) return printList(a_.currentPath_.empty() ? "Sheets" : base);
  auto drawn = [&] {
    const auto o = printOptions();
    std::vector<layouts::Page> pages;
    if (which_ == 3) pages.push_back(layouts::drawView(doc, viewToPrint(), o));
    else
      for (auto id : pagesToPrint()) pages.push_back(onOtherPaper(layouts::draw(doc, id, o)));
    return marked(std::move(pages), printDestination());
  };
  auto done = [&](const std::vector<layouts::Page>& pages, const std::string& said) {
    a_.print(said);
    if (const std::string note = layouts::notes(pages); !note.empty()) a_.print(note);
    layouts::PrintOptions keep = opt_;
    if (ownDefault_) keep.defaultWidth = defaultWidth_;
    a_.printPrefs_ = flat(layouts::optionsText(keep), '\n', '\x1f');
    a_.savePrefs();
    savePrintDestination();
    print_ = false;
  };
  PrintDestination& dest = printDestination();
  if (printer::available() && dest.toPrinter) {
    run([&] {
      const auto pages = drawn();
      const bool table = !dest.plotStyles.empty() && dest.plotStyles != "monochrome" && dest.plotStyles != "grayscale";
      const std::string said = printer::print(pages, base, jobSettings(dest, table || printOptions().color == layouts::ColorMode::Print || printOptions().color == layouts::ColorMode::Display));
      if (!said.empty()) done(pages, said);
    });
    return;
  }
  std::string path = saveFileDialog("Print to a file", {{"PDF", {"pdf"}}, {"SVG", {"svg"}}, {"PNG picture", {"png"}}, {"JPG picture", {"jpg"}}}, base + ".pdf");
  if (path.empty()) {
    if (!nativeDialogsAvailable()) a_.print("No file window on this system; type -Print <file.pdf> instead");
    return;
  }
  const auto ends = [&](const char* e) { return lower(path).ends_with(e); };
  if (!ends(".pdf") && !ends(".svg") && !ends(".png") && !ends(".jpg") && !ends(".jpeg")) path += ".pdf";
  run([&] {
    const auto pages = drawn();
    if (pages.empty()) throw GeometryError("choose a layout to print");
    std::vector<std::string> files = {path};
    if (ends(".pdf") && !eachFile_) layouts::savePdf(doc, pages, path, printOptions());
    else files = layouts::exportPages(doc, pages, path, printOptions());
    done(pages, "Printed " + std::to_string(pages.size()) + (pages.size() == 1 ? " page to " : " pages to ") +
                    (files.size() == 1 ? files[0] : std::to_string(files.size()) + " files, " + files.front() + " to " + files.back()));
    if (openAfter_) openWithSystem(files.front());
  });
}

void LayoutsUi::printWindow() {
  Document& doc = a_.doc_;
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  ImGui::SetNextWindowSize({980 * uiPx(), 720 * uiPx()}, ImGuiCond_Appearing);
  if (std::exchange(front_, false)) ImGui::SetNextWindowFocus();
  if (!ImGui::Begin("Print", &print_, ImGuiWindowFlags_NoCollapse)) return ImGui::End();
  const auto& all = doc.state().layouts;
  if (all.empty() && which_ != 4) which_ = 3;
  if (which_ == 4) syncList();
  ImGui::BeginChild("options", {385 * uiPx(), 0});
  ImGui::SeparatorText("Print");
  ImGui::RadioButton("Every sheet: 2D, 3D and BIM", &which_, 4);
  ImGui::RadioButton("A model view", &which_, 3);
  ImGui::BeginDisabled(all.empty());
  ImGui::RadioButton("The open layout", &which_, 0);
  ImGui::RadioButton("All layouts", &which_, 1);
  ImGui::RadioButton("Chosen layouts", &which_, 2);
  ImGui::EndDisabled();
  if (which_ == 2)
    for (auto& l : all) {
      bool on = chosen_.count(l.id) > 0;
      ImGui::Indent();
      if (ImGui::Checkbox((l.name + "##c" + std::to_string(l.id)).c_str(), &on)) on ? (void)chosen_.insert(l.id) : (void)chosen_.erase(l.id);
      ImGui::Unindent();
    }
  if (which_ == 3) modelOptions();
  if (which_ == 4) listOptions();
  const std::vector<LayoutId> pages = pagesToPrint();
  previewAt_ = std::clamp(previewAt_, 0, std::max(0, int(pages.size()) - 1));

  ImGui::SeparatorText("Destination");
  PrintDestination& dest = printDestination();
  destinationFields(dest, [&](const std::string& line) { a_.print(line); });
  const bool bimTicked = which_ == 4 && list_->ticked('B');
  const bool toPrinter = printer::available() && dest.toPrinter && !bimTicked;
  if (bimTicked && printer::available() && dest.toPrinter)
    ImGui::TextWrapped("BIM sheets come from Lapin as PDF, so this saves one PDF. Print that, or untick them to print here.");
  ImGui::TextDisabled(otherPaper_.empty() || which_ == 3 ? "At true size (1:1)" : "Made to fit, not to scale");
  if (!toPrinter) {
    ImGui::TextDisabled("As PDF, SVG, PNG or JPG, by its ending");
    if (which_ < 3) ImGui::Checkbox("A file for every layout", &eachFile_), ImGui::SameLine();
    ImGui::Checkbox("Open it afterwards", &openAfter_);
  }
  if (which_ < 3) {
    ImGui::SetNextItemWidth(160 * uiPx());
    if (ImGui::BeginCombo("Paper", otherPaper_.empty() ? "As the layout" : otherPaper_.c_str())) {
      if (ImGui::Selectable("As the layout", otherPaper_.empty())) otherPaper_.clear();
      for (auto& p : layouts::pageSizes())
        if (ImGui::Selectable(p.name.c_str(), otherPaper_ == p.name)) otherPaper_ = p.name;
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Another size makes a check print: the page is made smaller to fit, and is no longer to scale");
  }
  if (which_ == 4) ImGui::TextWrapped("Greys and Black only apply to every sheet. The other settings below are for 3D layouts: 2D and BIM sheets print as set up.");
  int vector = opt_.vector ? 0 : 1;
  if (ImGui::RadioButton("Vector", &vector, 0)) opt_.vector = true;
  ImGui::SameLine();
  if (ImGui::RadioButton("Raster", &vector, 1)) opt_.vector = false;
  int dpi = int(opt_.dpi);
  ImGui::SetNextItemWidth(90 * uiPx());
  if (ImGui::InputInt("dots per inch", &dpi, 0)) opt_.dpi = std::clamp(dpi, 72, 1200);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("For shaded and rendered details, and for everything in Raster");
  int color = int(opt_.color);
  ImGui::SetNextItemWidth(160 * uiPx());
  if (ImGui::Combo("Colour", &color, "Print colour\0Display colour\0Greys\0Black only\0")) opt_.color = layouts::ColorMode(color);

  ImGui::SeparatorText("Linetypes and line widths");
  ImGui::Checkbox("Print linetypes", &opt_.linetypes);
  float by = float(opt_.widthScale);
  ImGui::SetNextItemWidth(90 * uiPx());
  if (ImGui::InputFloat("times every line width", &by, 0, 0, "%.3g")) opt_.widthScale = std::clamp(double(by), 0.01, 100.0);
  ImGui::Checkbox("Own default width", &ownDefault_);
  if (ownDefault_) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble("mm", &defaultWidth_, 0, 0, "%.3g");
    defaultWidth_ = std::clamp(defaultWidth_, 0.01, 10.0);
  }
  auto small = [&](const char* t, double& v, double lo, double hi) {
    ImGui::SetNextItemWidth(70 * uiPx());
    ImGui::InputDouble(t, &v, 0, 0, "%.4g");
    if (!ImGui::IsItemActive()) v = std::clamp(v, lo, hi);
  };
  small("times every linetype pattern", opt_.patternScale, 0.001, 1000);
  small("mm, size of points", opt_.pointSize, 0, 50);
  small("mm, letters of text dots", opt_.dotHeight, 0.5, 50);
  ImGui::SeparatorText("Notes on the paper");
  auto stamp = [&](const char* t, std::string& s) {
    ImGui::SetNextItemWidth(230 * uiPx());
    ImGui::InputText(t, &s);
    ImGui::SameLine();
    ImGui::PushID(t);
    if (ImGui::SmallButton("+")) ImGui::OpenPopup("stamps");
    if (ImGui::BeginPopup("stamps")) {
      for (auto [name, code] : {std::pair{"File name", "%<FileName()>%"}, {"Date", "%<Date(\"dd-MM-yyyy\")>%"}, {"Layout name", "%<PageName()>%"}, {"Page number", "%<PageNumber()>%"},
                                {"Number of pages", "%<NumPages()>%"}, {"Notes of the file", "%<Notes()>%"}})
        if (ImGui::Selectable(name)) s += (s.empty() ? "" : "  ") + std::string(code);
      ImGui::EndPopup();
    }
    ImGui::PopID();
  };
  stamp("Top", opt_.top), stamp("Bottom", opt_.bottom);
  ImGui::SeparatorText("Visibility");
  ImGui::Checkbox("Locked objects", &opt_.lockedObjects);
  ImGui::Checkbox("Selected objects only", &opt_.onlySelected);
  ImGui::Checkbox("Margins", &opt_.margins);
  ImGui::Checkbox("Keep layers in the PDF", &opt_.pdfLayers);
  ImGui::SeparatorText("Settings");
  printSetups();
  ImGui::EndChild();
  ImGui::SameLine();

  ImGui::BeginGroup();
  const float foot = ImGui::GetFrameHeightWithSpacing() * (printNote_.empty() ? 1.f : 2.f);
  ImGui::BeginChild("preview", {0, -foot}, ImGuiChildFlags_Borders);
  if (which_ == 4) listPreview();
  else if (which_ == 3 || !pages.empty()) {
    if (pages.size() > 1) {
      if (ImGui::ArrowButton("##prev", ImGuiDir_Left) && previewAt_ > 0) --previewAt_;
      ImGui::SameLine();
      if (ImGui::ArrowButton("##next", ImGuiDir_Right) && previewAt_ + 1 < int(pages.size())) ++previewAt_;
      ImGui::SameLine();
      ImGui::Text("%s, %d of %zu", doc.layout(pages[std::size_t(previewAt_)])->name.c_str(), previewAt_ + 1, pages.size());
    }
    const LayoutId id = which_ == 3 ? 0 : pages[std::size_t(previewAt_)];
    layouts::PrintOptions o = printOptions();
    o.dpi = 60;                                       // enough for a preview
    char key[700];
    int n = std::snprintf(key, sizeof key, "%u %llu %d %d %d %d %d %d %g %g", id, (unsigned long long)doc.changeCounter(), int(opt_.color), int(opt_.vector),
                          int(opt_.linetypes), int(opt_.lockedObjects), int(opt_.onlySelected), int(opt_.margins), opt_.widthScale,
                          ownDefault_ ? defaultWidth_ : 0.0);
    layouts::ViewPrint v;
    if (which_ == 3) {
      v = viewToPrint();
      auto& d = v.view;
      std::snprintf(key + n, sizeof key - std::size_t(n), " %d %s %s %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d %g %g %g %g %g %g %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d %d %g %g",
                    pane_, d.kind.c_str(), d.display.c_str(), d.target.x, d.target.y, d.target.z, d.distance, d.yaw, d.pitch, d.roll, d.fov, int(d.parallel),
                    v.width, v.height, v.left, v.right, v.top, v.bottom, int(v.area), v.viewWidth, v.viewHeight, v.window.x0, v.window.y0, v.window.x1, v.window.y1,
                    v.scale, int(v.centered), int(v.corner), v.offsetX, v.offsetY);
    }
    const std::string whole = std::string(key) + "|" + otherPaper_ + "|" + layouts::optionsText(o) + (dest.cutMarks ? "|cut " + std::to_string(dest.bleed) : "");
    if (previewKey_ != whole) {
      previewKey_ = whole;
      preview_.reset(), printNote_.clear();
      try {
        preview_ = which_ == 3 ? layouts::drawView(doc, v, o) : onOtherPaper(layouts::draw(doc, id, o));
        printNote_ = layouts::notes({*preview_});
        if (dest.cutMarks) preview_ = layouts::withCutMarks(*preview_, dest.bleed);
      } catch (const std::exception& e) {
        printNote_ = e.what();
      }
    }
    if (preview_) {
      const ImVec2 room = ImGui::GetContentRegionAvail(), at = ImGui::GetCursorScreenPos();
      const float k = float(std::min(room.x / preview_->width, room.y / preview_->height));
      preview(*preview_, {at.x + (room.x - float(preview_->width) * k) / 2, at.y + (room.y - float(preview_->height) * k) / 2}, k);
    }
  }
  ImGui::EndChild();
  if (!printNote_.empty()) ImGui::TextWrapped("%s", printNote_.c_str());
  ImGui::BeginDisabled(which_ == 4 ? !list_->ticked() || (bimTicked && list_->reading.valid()) : !preview_);
  const bool go = ImGui::Button(toPrinter ? "Print" : "Save...", {110 * uiPx(), 0});
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Close", {110 * uiPx(), 0})) print_ = false;
  ImGui::EndGroup();
  ImGui::End();
  if (go) doPrint();
  if (!print_ && !picking_) list_->release();
}

}  // namespace ak::app
