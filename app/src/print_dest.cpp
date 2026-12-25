#include "print_dest.hpp"

#include "app.hpp"
#include "file_dialog.hpp"
#include "settings.hpp"

#include <akriti/draft/text.hpp>
#include <akriti/layouts.hpp>
#include <akriti/plotstyles.hpp>
#include <akriti/plotting.hpp>
#include <akriti/sheet_templates.hpp>
#include <akriti/version.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ak::app {

namespace {
namespace fs = std::filesystem;

fs::path destinationFile() { return settingsFolder() / "print-destination.txt"; }
std::string utf8(const fs::path& p) {
  const auto u = p.u8string();
  return {u.begin(), u.end()};
}
ImU32 colour(const Color& c, int a) { return IM_COL32(c.r, c.g, c.b, a); }

}  // namespace

PrintDestination& printDestination() {
  static PrintDestination d;
  static bool read = false;
  if (!std::exchange(read, true)) {
    std::ifstream f(destinationFile(), std::ios::binary);
    for (std::string line; std::getline(f, line);) {
      const auto eq = line.find('=');
      if (eq == std::string::npos) continue;
      const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
      if (k == "toPrinter") d.toPrinter = v == "1";
      if (k == "printer") d.printer.printer = v;
      if (k == "paper") d.printer.paper = v;
      if (k == "plotStyles") d.plotStyles = v;
      if (k == "cutMarks") d.cutMarks = v == "1";
      if (k == "bleed") d.bleed = std::clamp(std::atof(v.c_str()), 0.0, 50.0);
      if (k == "calibration") {
        const auto a = v.find('|'), b = v.rfind('|');
        if (a != std::string::npos && b > a) {
          const double x = std::atof(v.c_str() + a + 1), y = std::atof(v.c_str() + b + 1);
          if (x > 0.9 && x < 1.1 && y > 0.9 && y < 1.1) d.calibration[v.substr(0, a)] = {x, y};
        }
      }
    }
  }
  return d;
}

void savePrintDestination() {
  const PrintDestination& d = printDestination();
  std::ofstream f(destinationFile(), std::ios::binary);
  f << "toPrinter=" << d.toPrinter << "\nprinter=" << d.printer.printer << "\npaper=" << d.printer.paper << "\nplotStyles=" << d.plotStyles
    << "\ncutMarks=" << d.cutMarks << "\nbleed=" << d.bleed << "\n";
  for (auto& [name, k] : d.calibration) f << "calibration=" << name << "|" << k.first << "|" << k.second << "\n";
}

std::vector<layouts::Page> marked(std::vector<layouts::Page> pages, const PrintDestination& d) {
  if (d.cutMarks)
    for (auto& p : pages)
      if (!p.trim) p = layouts::withCutMarks(p, d.bleed);
  return pages;
}

printer::Settings jobSettings(const PrintDestination& d, bool color) {
  printer::Settings s = d.printer;
  s.color = color;
  // "" is the default printer; its calibration is kept under its name.
  std::string name = s.printer;
  if (name.empty()) {
    const auto all = d.printers.empty() ? printer::printers() : d.printers;
    if (!all.empty()) name = all.front();
  }
  if (auto it = d.calibration.find(name); it != d.calibration.end()) s.scaleX = it->second.first, s.scaleY = it->second.second;
  return s;
}

void destinationFields(PrintDestination& d, const std::function<void(const std::string&)>& said) {
  const float px = uiPx();
  if (printer::available()) {
    int to = d.toPrinter ? 1 : 0;
    if (ImGui::RadioButton("PDF##dest", &to, 0)) d.toPrinter = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("Printer or plotter", &to, 1)) d.toPrinter = true;
  }
  if (printer::available() && d.toPrinter) {
    if (!d.listed) d.printers = printer::printers(), d.listed = true;
    ImGui::SetNextItemWidth(230 * px);
    const std::string shown = d.printer.printer.empty() ? (d.printers.empty() ? "No printer" : d.printers.front() + " (default)") : d.printer.printer;
    if (ImGui::BeginCombo("Printer", shown.c_str())) {
      for (auto& n : d.printers)
        if (ImGui::Selectable(n.c_str(), n == d.printer.printer)) d.printer.printer = n, d.printer.paper.clear(), d.printer.driver.clear();
      ImGui::EndCombo();
    }
    const std::string name = d.printer.printer.empty() && !d.printers.empty() ? d.printers.front() : d.printer.printer;
    if (d.papersFor != name) d.papers = printer::papers(name), d.papersFor = name;
    ImGui::SetNextItemWidth(230 * px);
    if (ImGui::BeginCombo("Printer paper", d.printer.paper.empty() ? "Same size as the page" : d.printer.paper.c_str(), ImGuiComboFlags_HeightLarge)) {
      if (ImGui::Selectable("Same size as the page", d.printer.paper.empty())) d.printer.paper.clear();
      for (auto& p : d.papers) {
        char b[200];
        std::snprintf(b, sizeof b, "%s  (%.0f x %.0f mm)##%d", p.name.c_str(), p.width, p.height, p.id);
        if (ImGui::Selectable(b, p.name == d.printer.paper)) d.printer.paper = p.name;
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Borderless papers, where the printer has them, print right to the edge.\nA size the printer does not list is sent as a custom size.");
    if (ImGui::Button("Printer settings..."))
      try {
        printer::driverSettings(d.printer);
      } catch (const std::exception& e) {
        said(e.what());
      }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70 * px);
    ImGui::InputInt("Copies", &d.printer.copies, 0);
    d.printer.copies = std::clamp(d.printer.copies, 1, 999);
    if (ImGui::TreeNode("Calibration (for exact 1:1)")) {
      ImGui::TextWrapped("Print the test sheet, measure its 200 mm lines and type what you got.");
      auto& k = d.calibration.try_emplace(name, 1.0, 1.0).first->second;
      double mx = 200 / k.first, my = 200 / k.second;
      ImGui::SetNextItemWidth(90 * px);
      if (ImGui::InputDouble("mm across", &mx, 0, 0, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue) && mx > 180 && mx < 220) k.first *= 200 / mx;
      ImGui::SetNextItemWidth(90 * px);
      if (ImGui::InputDouble("mm up", &my, 0, 0, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue) && my > 180 && my < 220) k.second *= 200 / my;
      ImGui::TextDisabled("Correction %.3f%% across, %.3f%% up", (k.first - 1) * 100, (k.second - 1) * 100);
      if (ImGui::SmallButton("Reset")) k = {1, 1};
      ImGui::SameLine();
      if (ImGui::SmallButton("Print test sheet")) {
        try {
          const std::string s = printer::print({layouts::testSheet()}, AK_APP_NAME " test sheet", jobSettings(d, true));
          if (!s.empty()) said(s);
        } catch (const std::exception& e) {
          said(e.what());
        }
      }
      ImGui::TreePop();
    }
  }
  // Plot style table
  ImGui::SetNextItemWidth(180 * px);
  const std::string current = d.plotStyles.empty() ? "None" : d.plotStyles == "monochrome" ? "Monochrome" : d.plotStyles == "grayscale" ? "Grayscale" : utf8(fs::path(std::u8string(d.plotStyles.begin(), d.plotStyles.end())).filename());
  if (ImGui::BeginCombo("Plot style (CTB)", current.c_str())) {
    if (ImGui::Selectable("None", d.plotStyles.empty())) d.plotStyles.clear();
    if (ImGui::Selectable("Monochrome", d.plotStyles == "monochrome")) d.plotStyles = "monochrome";
    if (ImGui::Selectable("Grayscale", d.plotStyles == "grayscale")) d.plotStyles = "grayscale";
    std::error_code ec;
    for (auto& f : fs::directory_iterator(settingsFolder() / "plotstyles", ec))
      if (f.path().extension() == ".ctb" || f.path().extension() == ".CTB") {
        const std::string p = utf8(f.path());
        if (ImGui::Selectable(utf8(f.path().filename()).c_str(), p == d.plotStyles)) d.plotStyles = p;
      }
    ImGui::Separator();
    if (ImGui::Selectable("Load a .ctb file...")) {
      const std::string from = openFileDialog("Plot style table", {{"Plot style tables", {"ctb"}}});
      if (!from.empty()) {
        const fs::path src{std::u8string(from.begin(), from.end())}, dir = settingsFolder() / "plotstyles";
        fs::create_directories(dir, ec);
        const fs::path to = dir / src.filename();
        fs::copy_file(src, to, fs::copy_options::overwrite_existing, ec);
        try {
          plotstyles::find(utf8(ec ? src : to));
          d.plotStyles = utf8(ec ? src : to);
        } catch (const std::exception& e) {
          said(e.what());
        }
      }
    }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Colour number to printed colour and line width, as in AutoCAD and GstarCAD");
  ImGui::Checkbox("Cut marks", &d.cutMarks);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Prints on a larger sheet with marks to trim to the exact size: edge to edge on any printer");
  if (d.cutMarks) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(60 * px);
    ImGui::InputDouble("mm bleed", &d.bleed, 0, 0, "%.3g");
    d.bleed = std::clamp(d.bleed, 0.0, 50.0);
  }
}

void drawPagePreview(ImDrawList* dl, const layouts::Page& p, ImVec2 at, float k) {
  auto pt = [&](const layouts::P2& q) { return ImVec2(at.x + float(q[0]) * k, at.y + float(p.height - q[1]) * k); };
  dl->AddRectFilled(at, {at.x + float(p.width) * k, at.y + float(p.height) * k}, IM_COL32(255, 255, 255, 255));
  dl->PushClipRect(at, {at.x + float(p.width) * k, at.y + float(p.height) * k}, true);
  for (auto& g : p.groups) {
    if (g.clip) dl->PushClipRect(pt({g.clip->x0, g.clip->y1}), pt({g.clip->x1, g.clip->y0}), true);
    for (auto& i : g.items) {
      const ImU32 c = colour(i.pen.color, i.alpha);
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
            if (l.size() == 4) dl->AddQuadFilled(pt({l[0].x, l[0].y}), pt({l[1].x, l[1].y}), pt({l[2].x, l[2].y}), pt({l[3].x, l[3].y}), c);
            else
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
        const bool turned = i.across[0] != 0 || i.across[1] != 0 || i.up[0] != 0 || i.up[1] != 0;
        const layouts::P2 u = turned ? i.across : layouts::P2{i.w, 0}, v = turned ? i.up : layouts::P2{0, i.h};
        const int step = std::max(1, i.pxW / 320);
        auto corner = [&](int x, int y) {
          const double a = double(x) / i.pxW, b = 1 - double(y) / i.pxH;
          return pt({i.at[0] + u[0] * a + v[0] * b, i.at[1] + u[1] * a + v[1] * b});
        };
        for (int y = 0; y < i.pxH; y += step)
          for (int x = 0; x < i.pxW;) {
            auto px = [&](int at_) { return &(*i.rgb)[(std::size_t(y) * i.pxW + at_) * 3]; };
            const std::uint8_t* s = px(x);
            int n = x + step;
            while (n < i.pxW && std::abs(px(n)[0] - s[0]) + std::abs(px(n)[1] - s[1]) + std::abs(px(n)[2] - s[2]) < 12) n += step;
            const int from = x;
            x = n;
            if (s[0] > 250 && s[1] > 250 && s[2] > 250) continue;
            const int to = std::min(n, i.pxW), low = std::min(y + step, i.pxH);
            dl->AddQuadFilled(corner(from, y), corner(to, y), corner(to, low), corner(from, low), IM_COL32(s[0], s[1], s[2], i.alpha));
          }
      }
    }
    if (g.clip) dl->PopClipRect();
  }
  dl->PopClipRect();
}

bool SheetTemplateWindow::draw(std::string& templateName, double& w, double& h) {
  if (!open) return false;
  const float px = uiPx();
  bool create = false;
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (std::exchange(front, false)) ImGui::SetNextWindowFocus();
  if (ImGui::Begin("New sheet from template", &open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
    const auto all = sheets::templates::all();
    templ = std::clamp(templ, 0, int(all.size()) - 1);
    const auto& t = all[std::size_t(templ)];
    ImGui::SetNextItemWidth(260 * px);
    if (ImGui::BeginCombo("Template", t.name.c_str())) {
      for (std::size_t i = 0; i < all.size(); ++i) {
        if (ImGui::Selectable(all[i].name.c_str(), int(i) == templ)) templ = int(i), margin = -1;
        if (ImGui::IsItemHovered() && !all[i].about.empty()) ImGui::SetTooltip("%s", all[i].about.c_str());
      }
      ImGui::EndCombo();
    }
    if (ImGui::SmallButton("Add a template file...")) {
      const std::string from = openFileDialog("Sheet template", {{"Sheet templates", {"shtemplate"}}});
      if (!from.empty()) {
        std::error_code ec;
        const fs::path src{std::u8string(from.begin(), from.end())}, dir = settingsFolder() / "templates";
        fs::create_directories(dir, ec);
        fs::copy_file(src, dir / src.filename(), fs::copy_options::overwrite_existing, ec);
      }
    }
    const auto& sizes = layouts::pageSizes();
    ImGui::SetNextItemWidth(120 * px);
    size = std::clamp(size, -1, int(sizes.size()) - 1);
    if (ImGui::BeginCombo("Paper", size < 0 ? "Custom" : sizes[std::size_t(size)].name.c_str())) {
      for (std::size_t i = 0; i < sizes.size(); ++i)
        if (ImGui::Selectable(sizes[i].name.c_str(), int(i) == size)) size = int(i);
      if (ImGui::Selectable("Custom", size < 0)) size = -1;
      ImGui::EndCombo();
    }
    if (size < 0) {
      ImGui::SetNextItemWidth(90 * px);
      ImGui::InputDouble("x##cw", &width, 0, 0, "%.6g");
      ImGui::SameLine();
      ImGui::SetNextItemWidth(90 * px);
      ImGui::InputDouble("mm##ch", &height, 0, 0, "%.6g");
    } else {
      ImGui::RadioButton("Landscape", landscape) ? void(landscape = true) : void();
      ImGui::SameLine();
      ImGui::RadioButton("Portrait", !landscape) ? void(landscape = false) : void();
    }
    if (margin < 0) margin = t.margin;
    ImGui::SetNextItemWidth(90 * px);
    ImGui::InputDouble("mm margin", &margin, 0, 0, "%.3g");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("0 prints to the very edge: needs a borderless paper or cut marks");
    margin = std::clamp(margin, 0.0, 100.0);
    ImGui::InputText("Sheet name", &name);
    ImGui::Checkbox("Show the drawing in it", &drawing);
    const auto names = sheets::templates::fields(t);
    if (!names.empty()) ImGui::SeparatorText("Title block");
    for (auto& f : names) {
      ImGui::SetNextItemWidth(260 * px);
      ImGui::InputText(f.c_str(), &words[f]);
    }
    if (ImGui::Button("Create", {110 * px, 0})) {
      templateName = t.name;
      if (size < 0) w = width, h = height;
      else {
        const auto& s = sizes[std::size_t(size)];
        w = landscape ? s.height : s.width, h = landscape ? s.width : s.height;
      }
      create = true, open = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {110 * px, 0}) || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape))) open = false;
  }
  ImGui::End();
  return create;
}

}  // namespace ak::app
