// The Print window: layouts or one model view, to a PDF at true size, with a preview.
#include "layout_view.hpp"

#include "app.hpp"
#include "file_dialog.hpp"
#include "printer.hpp"

#include <akriti/draft/text.hpp>
#include <akriti/geometry.hpp>
#include <akriti/render/detail.hpp>

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <utility>

namespace ak::app {

void openWithSystem(const std::string& p);              // draft/files.cpp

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

// Draws a page as it will print.
void LayoutsUi::preview(const layouts::Page& p, ImVec2 at, float k) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  auto pt = [&](const layouts::P2& q) { return ImVec2(at.x + float(q[0]) * k, at.y + float(p.height - q[1]) * k); };
  dl->AddRectFilled(at, {at.x + float(p.width) * k, at.y + float(p.height) * k}, IM_COL32(255, 255, 255, 255));
  dl->PushClipRect(at, {at.x + float(p.width) * k, at.y + float(p.height) * k}, true);
  for (auto& g : p.groups) {
    if (g.clip) dl->PushClipRect(pt({g.clip->x0, g.clip->y1}), pt({g.clip->x1, g.clip->y0}), true);
    for (auto& i : g.items) {
      const ImU32 c = im(i.pen.color);
      if (i.kind == layouts::Item::Stroke) {
        const float w = std::max(1.f, float(i.pen.width) * k);
        for (auto& path : i.paths) {
          std::vector<std::vector<Vec3>> parts;
          std::vector<Vec3> line;
          for (auto& q : path) line.push_back({q[0], q[1], 0});
          if (!i.dashes.empty() && k * i.dashes[0] > 1.5) parts = dashPath(line, i.dashes, 1);
          else parts = {line};
          for (auto& part : parts) {
            std::vector<ImVec2> q;
            for (auto& v : part) q.push_back(pt({v.x, v.y}));
            dl->AddPolyline(q.data(), int(q.size()), c, w);
          }
        }
      } else if (i.kind == layouts::Item::Fill) {
        std::vector<std::vector<draft::P2>> loops;
        for (auto& l : i.paths) {
          loops.emplace_back();
          for (auto& q : l) loops.back().push_back({q[0], q[1]});
        }
        if (i.nonzero) {                                // loops that overlap: each by itself
          for (auto& l : loops)
            for (auto& f : draft::fillPieces({l}, false)) dl->AddQuadFilled(pt({f[0].x, f[0].y}), pt({f[1].x, f[1].y}), pt({f[2].x, f[2].y}), pt({f[3].x, f[3].y}), c);
          continue;
        }
        for (auto& f : draft::fillPieces(loops, false))
          dl->AddQuadFilled(pt({f[0].x, f[0].y}), pt({f[1].x, f[1].y}), pt({f[2].x, f[2].y}), pt({f[3].x, f[3].y}), c);
      } else if (i.kind == layouts::Item::Text) {
        const float size = float(i.height) * k * 1.35f, ang = float(-i.angleDeg * 3.14159265358979 / 180);
        const ImVec2 b = pt(i.at), ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, i.text.c_str());
        const int v0 = dl->VtxBuffer.Size;
        dl->AddText(ImGui::GetFont(), size, {b.x - ts.x / 2, b.y - size * 0.82f}, c, i.text.c_str());
        for (int v = v0; v < dl->VtxBuffer.Size; ++v) {
          ImVec2& x = dl->VtxBuffer[v].pos;
          const float dx = x.x - b.x, dy = x.y - b.y;
          x = {b.x + dx * std::cos(ang) - dy * std::sin(ang), b.y + dx * std::sin(ang) + dy * std::cos(ang)};
        }
      } else if (i.rgb && i.pxW > 0) {
        // A coarse picture of the picture: one square for every few pixels, equal ones as one.
        const int step = std::max(1, i.pxW / 320);
        const float dx = float(i.w) * k * step / i.pxW, dy = float(i.h) * k * step / i.pxH;
        const ImVec2 o = pt({i.at[0], i.at[1] + i.h});
        for (int y = 0; y < i.pxH; y += step)
          for (int x = 0; x < i.pxW;) {
            auto px = [&](int at) { return &(*i.rgb)[(std::size_t(y) * i.pxW + at) * 3]; };
            const std::uint8_t* s = px(x);
            int n = x + step;
            while (n < i.pxW && std::abs(px(n)[0] - s[0]) + std::abs(px(n)[1] - s[1]) + std::abs(px(n)[2] - s[2]) < 12) n += step;
            const int from = x;
            x = n;
            if (s[0] > 250 && s[1] > 250 && s[2] > 250) continue;
            const ImVec2 q{o.x + dx * float(from / step), o.y + dy * float(y / step)};
            dl->AddRectFilled(q, {q.x + dx * float((n - from) / step) + 0.5f, q.y + dy + 0.5f}, IM_COL32(s[0], s[1], s[2], 255));
          }
      }
    }
    if (g.clip) dl->PopClipRect();
  }
  dl->PopClipRect();
}

void LayoutsUi::doPrint() {
  Document& doc = a_.doc_;
  std::string base = a_.currentPath_.empty() ? (which_ == 3 ? "Model" : "Layouts") : fileName(a_.currentPath_);
  base = base.substr(0, base.rfind('.'));
  auto drawn = [&] {
    const auto o = printOptions();
    std::vector<layouts::Page> pages;
    if (which_ == 3) pages.push_back(layouts::drawView(doc, viewToPrint(), o));
    else
      for (auto id : pagesToPrint()) pages.push_back(onOtherPaper(layouts::draw(doc, id, o)));
    return pages;
  };
  auto done = [&](const std::vector<layouts::Page>& pages, const std::string& said) {
    a_.print(said);
    if (const std::string note = layouts::notes(pages); !note.empty()) a_.print(note);
    layouts::PrintOptions keep = opt_;
    if (ownDefault_) keep.defaultWidth = defaultWidth_;
    a_.printPrefs_ = flat(layouts::optionsText(keep), '\n', '\x1f');
    a_.savePrefs();
    print_ = false;
  };
  if (toPrinter_) {
    run([&] {
      const auto pages = drawn();
      const std::string said = printer::print(pages, base);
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
  if (all.empty()) which_ = 3;
  ImGui::BeginChild("options", {385 * uiPx(), 0});
  ImGui::SeparatorText("Print");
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
  const std::vector<LayoutId> pages = pagesToPrint();
  previewAt_ = std::clamp(previewAt_, 0, std::max(0, int(pages.size()) - 1));

  ImGui::SeparatorText("Destination");
  if (printer::available()) {
    int to = toPrinter_ ? 1 : 0;
    if (ImGui::RadioButton("PDF", &to, 0)) toPrinter_ = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("Printer", &to, 1)) toPrinter_ = true;
    ImGui::TextDisabled(otherPaper_.empty() || which_ == 3 ? "At true size (1:1)" : "Made to fit, not to scale");
  } else {
    ImGui::TextUnformatted(otherPaper_.empty() || which_ == 3 ? "A file, at true size (1:1)" : "A file, made to fit, not to scale");
  }
  if (!toPrinter_) {
    ImGui::TextDisabled("As PDF, SVG, PNG or JPG, by its ending");
    if (which_ != 3) ImGui::Checkbox("A file for every layout", &eachFile_), ImGui::SameLine();
    ImGui::Checkbox("Open it afterwards", &openAfter_);
  }
  if (which_ != 3) {
    ImGui::SetNextItemWidth(160 * uiPx());
    if (ImGui::BeginCombo("Paper", otherPaper_.empty() ? "As the layout" : otherPaper_.c_str())) {
      if (ImGui::Selectable("As the layout", otherPaper_.empty())) otherPaper_.clear();
      for (auto& p : layouts::pageSizes())
        if (ImGui::Selectable(p.name.c_str(), otherPaper_ == p.name)) otherPaper_ = p.name;
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Another size makes a check print: the page is made smaller to fit, and is no longer to scale");
  }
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
  if (which_ == 3 || !pages.empty()) {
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
    const std::string whole = std::string(key) + "|" + otherPaper_ + "|" + layouts::optionsText(o);
    if (previewKey_ != whole) {
      previewKey_ = whole;
      preview_.reset(), printNote_.clear();
      try {
        preview_ = which_ == 3 ? layouts::drawView(doc, v, o) : onOtherPaper(layouts::draw(doc, id, o));
        printNote_ = layouts::notes({*preview_});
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
  ImGui::BeginDisabled(!preview_);
  const bool go = ImGui::Button(toPrinter_ ? "Print..." : "Print", {110 * uiPx(), 0});
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Close", {110 * uiPx(), 0})) print_ = false;
  ImGui::EndGroup();
  ImGui::End();
  if (go) doPrint();
}

}  // namespace ak::app
