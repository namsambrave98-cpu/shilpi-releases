// Opening, saving and plotting.
#include "ui.hpp"

#include "../file_dialog.hpp"

#include <akriti/draft/file.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace ak::app {

using namespace ak::draft;
namespace fs = std::filesystem;

namespace {
fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }

fs::path programFolder() {
#if defined(_WIN32)
  wchar_t b[4096];
  DWORD n = GetModuleFileNameW(nullptr, b, 4096);
  return fs::path(std::wstring(b, n)).parent_path();
#else
  std::error_code ec;
  auto p = fs::read_symlink("/proc/self/exe", ec);
  return ec ? fs::current_path() : p.parent_path();
#endif
}
fs::path ownFolder() {
  fs::path p;
  if (const char* e = std::getenv("AKRITI_HOME")) p = u8(e);
#if defined(_WIN32)
  else if (const wchar_t* a = _wgetenv(L"LOCALAPPDATA")) p = fs::path(a) / "Akriti";
#else
  else if (const char* h = std::getenv("HOME")) p = u8(h) / ".local" / "share" / "akriti";
#endif
  else p = fs::temp_directory_path() / "akriti";
  std::error_code ec;
  fs::create_directories(p, ec);
  return p;
}
std::optional<std::string> slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return {};
  std::ostringstream o;
  o << f.rdbuf();
  return o.str();
}
// Written beside the target and moved over it, so a failed save never leaves half a file.
bool spill(const fs::path& p, const std::string& s) {
  fs::path t = p;
  t += ".part";
  {
    std::ofstream f(t, std::ios::binary);
    f.write(s.data(), std::streamsize(s.size()));
    if (!f.flush()) return false;
  }
  std::error_code ec;
  fs::rename(t, p, ec);
  if (ec) { fs::copy_file(t, p, fs::copy_options::overwrite_existing, ec); std::error_code e2; fs::remove(t, e2); }
  return !ec;
}

// Runs the DWG converter that sits next to the program, without a console window.
int convert(const std::vector<fs::path>& args) {
#if defined(_WIN32)
  fs::path exe = programFolder() / "akriti-dwg.exe";
  std::error_code ec;
  if (!fs::exists(exe, ec)) return -1;
  std::wstring line = L"\"" + exe.wstring() + L"\"";
  for (auto& a : args) line += L" \"" + a.wstring() + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return -1;
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return int(code);
#else
  fs::path exe = programFolder() / "akriti-dwg";
  if (const char* e = std::getenv("AKRITI_DWG")) exe = e;
  std::error_code ec;
  if (!fs::exists(exe, ec)) return -1;
  std::vector<std::string> s{exe.string()};
  for (auto& a : args) s.push_back(a.string());
  std::vector<char*> v;
  for (auto& a : s) v.push_back(a.data());
  v.push_back(nullptr);
  pid_t pid;
  if (posix_spawn(&pid, s[0].c_str(), nullptr, nullptr, v.data(), environ)) return -1;
  int st = 0;
  waitpid(pid, &st, 0);
  return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
#endif
}
std::string ending(const std::string& p) { return lower(str(u8(p).extension())); }
fs::path scratch(const char* end) {
  static int n = 0;
#if defined(_WIN32)
  auto pid = GetCurrentProcessId();
#else
  auto pid = getpid();
#endif
  fs::path d = ownFolder() / "work";
  std::error_code ec;
  fs::create_directories(d, ec);
  return d / ("a" + std::to_string(pid) + "-" + std::to_string(++n) + end);
}
void openWithSystem(const std::string& p) {
#if defined(_WIN32)
  ShellExecuteW(nullptr, L"open", u8(p).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
  (void)p;
#endif
}
struct Paper { const char* n; double w, h; };
const Paper kPapers[] = {{"A4", 297, 210}, {"A3", 420, 297}, {"A2", 594, 420}, {"A1", 841, 594}, {"A0", 1189, 841}, {"Letter", 279.4, 215.9}, {"Tabloid", 431.8, 279.4}, {"Arch D", 914.4, 609.6}};
}  // namespace

bool DraftUi::open(const std::string& path) {
  for (std::size_t i = 0; i < docs_.size(); ++i) if (!docs_[i]->path.empty() && sameName(docs_[i]->path, path)) { cur_ = int(i); return true; }
  const std::string e = ending(path);
  std::optional<std::string> text;
  fs::path copy;
  std::string notes;
  if (e == ".akd") text = slurp(u8(path));
  else {
    // The converter works on a private copy, which saving later uses to keep what Akriti does not show.
    copy = scratch(e.c_str());
    std::error_code ec;
    fs::copy_file(u8(path), copy, fs::copy_options::overwrite_existing, ec);
    if (ec) { print("Could not read " + path + "."); return false; }
    fs::path out = scratch(".akd");
    int r = convert({"read", copy, out});
    if (r < 0) { print("The DWG part of Akriti (akriti-dwg) is missing next to the program."); return false; }
    text = slurp(out);
    if (auto n = slurp(out.string() + ".txt")) notes = *n;
    fs::remove(out, ec);
    fs::remove(out.string() + ".txt", ec);
    if (r > 0) text.reset();
  }
  if (!text) { print("Could not open " + str(u8(path).filename()) + ". " + notes); return false; }
  auto k = std::make_unique<Drawing>([this](const std::string& s) { print(s); });
  std::string why;
  if (!readDrawing(*text, k->db, why)) { print("Could not open " + str(u8(path).filename()) + ". " + why); return false; }
  k->name = str(u8(path).filename());
  k->path = path;
  k->source = str(copy);
  k->saved = k->db.change();
  // An untouched first drawing gives way to the one opened.
  if (docs_.size() == 1 && docs_[0]->path.empty() && !docs_[0]->dirty()) docs_.clear();
  docs_.push_back(std::move(k));
  cur_ = int(docs_.size()) - 1;
  hot_.clear();
  print("Opened " + d().name + ": " + std::to_string(d().db.size()) + " objects, " + std::to_string(d().db.tables().layers.size()) + " layers.");
  if (!why.empty()) print(why);
  while (!notes.empty() && (notes.back() == '\n' || notes.back() == '\r')) notes.pop_back();
  if (!notes.empty()) print(notes);
  return true;
}

void DraftUi::openDialog() {
  std::string p = openFileDialog("Open a drawing", {{"Drawings", {"dwg", "dxf", "akd"}}, {"All files", {"*"}}});
  if (p.empty()) return;
  if (handles(p)) open(p);
  else host_.openOther(p);
}

bool DraftUi::saveTo(const std::string& path) {
  if (ses().busy()) ses().escape();
  const std::string e = ending(path), text = writeDrawing(d().db, ending(path) != ".akd");
  std::error_code ec;
  if (e == ".akd") {
    if (!spill(u8(path), text)) { print("Could not write " + path + "."); return false; }
  } else {
    fs::path in = scratch(".akd"), out = scratch(e.c_str());
    if (!spill(in, text)) { print("Could not write a temporary file."); return false; }
    std::vector<fs::path> args{"write", in, out};
    if (!d().source.empty()) args.push_back(u8(d().source));
    int r = convert(args);
    std::string notes;
    if (auto n = slurp(out.string() + ".txt")) notes = *n;
    fs::remove(in, ec);
    fs::remove(out.string() + ".txt", ec);
    if (r != 0) { print(r < 0 ? "The DWG part of Akriti (akriti-dwg) is missing next to the program." : "Could not save. " + notes); return false; }
    // The version before stays beside it, as other drafting programs do.
    if (fs::exists(u8(path), ec)) { fs::path bak = u8(path); bak.replace_extension(".bak"); fs::copy_file(u8(path), bak, fs::copy_options::overwrite_existing, ec); }
    ec.clear();
    fs::copy_file(out, u8(path), fs::copy_options::overwrite_existing, ec);
    if (ec) { print("Could not write " + path + ". Is it open in another program?"); std::error_code e2; fs::remove(out, e2); return false; }
    // From now on the saved file is what later saves build on, with its new object numbers.
    if (auto back = [&]() -> std::optional<std::string> {
          fs::path again = scratch(".akd");
          if (convert({"read", out, again}) != 0) return {};
          auto t = slurp(again);
          std::error_code e2;
          fs::remove(again, e2);
          fs::remove(again.string() + ".txt", e2);
          return t;
        }()) {
      // Only the handles are taken over, in order, when the count agrees.
      MemDb q;
      std::string why;
      if (readDrawing(*back, q, why)) {
        bool same = true;
        std::vector<std::string> spaces{""};
        for (auto& l : d().db.tables().layouts) spaces.push_back(l.name);
        for (auto& sp : spaces) same &= q.orderOf(sp).size() == d().db.orderOf(sp).size();
        if (same) {
          for (auto& sp : spaces) {
            auto &a = d().db.orderOf(sp), &b = q.orderOf(sp);
            for (std::size_t i = 0; i < a.size(); ++i) d().db.setHandle(a[i], q.get(b[i])->handle);
          }
          if (!d().source.empty()) fs::remove(u8(d().source), ec);
          d().source = str(out);
        } else fs::remove(out, ec);
      }
    }
    if (!notes.empty()) { while (!notes.empty() && notes.back() == '\n') notes.pop_back(); print(notes); }
  }
  d().path = path;
  d().name = str(u8(path).filename());
  d().saved = d().db.change();
  print("Saved " + d().name + ".");
  return true;
}

// WBLOCK: the gathered objects become a drawing file, their base point at 0,0.
void DraftUi::writeBlock() {
  auto& b = ses().outbox;
  std::string p = saveFileDialog("Write to a new drawing", {{"AutoCAD and GstarCAD 2018 drawing", {"dwg"}}, {"DXF", {"dxf"}}, {"Akriti drawing text", {"akd"}}}, "new block.dwg");
  if (p.empty()) return;
  if (!handles(p)) p += ".dwg";
  MemDb q;
  Tables t = b.tables;
  t.layouts = {LayoutDef{}};
  q.setTables(t);
  for (auto e : b.entities) {
    transform(e, Xform::move(-b.base));
    e.handle.clear();
    e.group.clear();
    e.space.clear();
    if (e.type != EType::Viewport) q.add(e);
  }
  const std::string e = ending(p), text = writeDrawing(q, e != ".akd");
  bool good = false;
  if (e == ".akd") good = spill(u8(p), text);
  else {
    std::error_code ec;
    fs::path in = scratch(".akd"), out = scratch(e.c_str());
    if (spill(in, text) && convert({"write", in, out}) == 0) { ec.clear(); fs::copy_file(out, u8(p), fs::copy_options::overwrite_existing, ec); good = !ec; }
    std::error_code e2;
    fs::remove(in, e2);
    fs::remove(out, e2);
    fs::remove(out.string() + ".txt", e2);
  }
  print(good ? std::to_string(q.size()) + " object(s) written to " + str(u8(p).filename()) + "." : "Could not write " + p + ".");
}

// A script file: typed input, one answer after another. A blank line is Enter, ';' starts a remark.
void DraftUi::runScript() {
  std::string p = openFileDialog("Run a script", {{"Scripts", {"scr", "txt"}}, {"All files", {"*"}}});
  if (p.empty()) return;
  auto t = slurp(u8(p));
  if (!t) { print("Could not read " + p + "."); return; }
  std::istringstream f(*t);
  for (std::string l; std::getline(f, l);) {
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty() && l[0] == ';') continue;
    if (l.empty()) { if (ses().busy()) ses().enter(); }
    else ses().script(l);
    requests();
  }
  print("Script finished.");
}

bool DraftUi::save(bool as) {
  if (!as && !d().path.empty()) return saveTo(d().path);
  std::string def = d().path.empty() ? d().name + ".dwg" : d().name;
  std::string p = saveFileDialog("Save drawing", {{"AutoCAD and GstarCAD 2018 drawing", {"dwg"}}, {"DXF", {"dxf"}}, {"Akriti drawing text", {"akd"}}}, def);
  if (p.empty()) return false;
  if (!handles(p)) p += ".dwg";
  return saveTo(p);
}

// ---- plot -------------------------------------------------------------------------------------------------------------

static PlotJob jobOf(const MemDb& db, const std::string& space) {
  PlotJob j;
  j.space = space;
  for (auto& l : db.tables().layouts) if (l.name == space) j.width = l.width, j.height = l.height, j.margin = l.margin, j.colours = l.plotStyle, j.unit = l.unit, j.ox = l.ox, j.oy = l.oy;
  return j;
}

bool DraftUi::plotPdf(const std::string& path) {
  auto& p = plotSet_;
  const std::string& sp = d().db.space;
  std::vector<PlotJob> pages;
  if (!sp.empty()) {
    if (p.what == 3) for (auto& l : d().db.tables().layouts) { if (!d().db.orderOf(l.name).empty()) pages.push_back(jobOf(d().db, l.name)); }
    else pages.push_back(jobOf(d().db, sp));
    for (auto& j : pages) j.lineweights = p.weights;
  } else {
    PlotJob j;
    for (auto& q : kPapers) if (p.paper == q.n) j.width = p.landscape ? q.w : q.h, j.height = p.landscape ? q.h : q.w;
    if (p.what == 0) { P2 h{double(areaSize_.x) / 2, double(areaSize_.y) / 2}; h = h * d().view().pixel; j.window = {d().view().center - h, d().view().center + h}; }
    if (p.what == 2) j.window = p.window;
    j.scale = p.fit ? 0 : 1 / std::max(1e-9, p.scale);
    if (sameName(d().db.tables().insunits, "Inches") && !p.fit) j.scale *= 1;   // the scale is paper mm to drawing units
    j.centre = p.centre;
    j.offX = p.offX;
    j.offY = p.offY;
    j.lineweights = p.weights;
    j.colours = p.style == 1 ? "Monochrome" : p.style == 2 ? "Grey" : "Colour";
    pages.push_back(j);
  }
  if (pages.empty()) { print("Nothing to plot."); return false; }
  std::string pdf = draft::plotPdf(d().db, pages);
  if (!spill(u8(path), pdf)) { print("Could not write " + path + "."); return false; }
  print("Plotted to " + str(u8(path).filename()) + ", " + std::to_string(pages.size()) + (pages.size() == 1 ? " page." : " pages."));
  return true;
}

void DraftUi::plotWindow() {
  if (!plot_) return;
  auto& p = plotSet_;
  ImGui::SetNextWindowSize({620 * ui_, 400 * ui_}, ImGuiCond_Appearing);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("Plot", &plot_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) plot_ = false;
    const bool model = d().db.space.empty();
    ImGui::BeginChild("l", {280 * ui_, -36 * ui_});
    const float w = 150 * ui_;
    if (model) {
      ImGui::SetNextItemWidth(w);
      if (ImGui::BeginCombo("Paper", p.paper.c_str())) { for (auto& q : kPapers) if (ImGui::Selectable(q.n, p.paper == q.n)) p.paper = q.n; ImGui::EndCombo(); }
      if (ImGui::RadioButton("Landscape", p.landscape)) p.landscape = true;
      ImGui::SameLine();
      if (ImGui::RadioButton("Portrait", !p.landscape)) p.landscape = false;
      ImGui::SeparatorText("What to plot");
      ImGui::RadioButton("What is on screen", &p.what, 0);
      ImGui::RadioButton("Everything", &p.what, 1);
      if (ImGui::RadioButton("Window", p.what == 2)) { if (p.window.valid()) p.what = 2; else pickPlotWindow_ = true, plot_ = false, print("Specify the window to plot: click two corners."); }
      ImGui::SameLine();
      if (ImGui::SmallButton("Pick <")) pickPlotWindow_ = true, plot_ = false, print("Specify the window to plot: click two corners.");
      ImGui::SeparatorText("Scale");
      ImGui::Checkbox("Fit to paper", &p.fit);
      if (!p.fit) {
        ImGui::SetNextItemWidth(w);
        std::string now = "1:" + formatLength(p.scale, 2, 3);
        if (ImGui::BeginCombo("##sc", now.c_str())) { for (double k : {1., 2., 5., 10., 20., 25., 50., 75., 100., 200., 250., 500., 1000.}) if (ImGui::Selectable(("1:" + formatLength(k, 2, 0)).c_str())) p.scale = k; ImGui::EndCombo(); }
        numberField("units per mm", p.scale, 80 * ui_);
        p.scale = std::max(1e-9, p.scale);
      }
      ImGui::Checkbox("Centre on the paper", &p.centre);
      if (!p.centre) { numberField("From left, mm", p.offX, 80 * ui_); numberField("From bottom, mm", p.offY, 80 * ui_); }
      ImGui::SeparatorText("Colours");
      ImGui::RadioButton("Colour", &p.style, 0);
      ImGui::SameLine();
      ImGui::RadioButton("Black", &p.style, 1);
      ImGui::SameLine();
      ImGui::RadioButton("Grey", &p.style, 2);
    } else {
      ImGui::Text("Sheet: %s", d().db.space.c_str());
      auto j = jobOf(d().db, d().db.space);
      ImGui::Text("%.0f x %.0f mm, full size, %s", j.width, j.height, j.colours.c_str());
      if (ImGui::Button("Page setup...")) pagesetup_ = true;
      ImGui::Spacing();
      if (ImGui::RadioButton("This sheet", p.what != 3)) p.what = 1;
      if (ImGui::RadioButton("Every sheet in one PDF", p.what == 3)) p.what = 3;
    }
    ImGui::Checkbox("Use line weights", &p.weights);
    ImGui::EndChild();
    ImGui::SameLine();
    // Preview: the same pieces the PDF gets.
    ImGui::BeginChild("r", {0, -36 * ui_}, ImGuiChildFlags_Borders);
    PlotJob j;
    if (model) for (auto& q : kPapers) { if (p.paper == q.n) j.width = p.landscape ? q.w : q.h, j.height = p.landscape ? q.h : q.w; }
    else j = jobOf(d().db, d().db.space);
    ImVec2 o = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    float k = std::min(av.x / float(j.width), av.y / float(j.height)) * 0.94f;
    ImVec2 a{o.x + (av.x - float(j.width) * k) / 2, o.y + (av.y - float(j.height) * k) / 2}, b{a.x + float(j.width) * k, a.y + float(j.height) * k};
    auto* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 255));
    if (model) {
      Box2 win;
      P2 h = P2{double(areaSize_.x) / 2, double(areaSize_.y) / 2} * d().view().pixel;
      if (p.what == 0) win = {d().view().center - h, d().view().center + h};
      else if (p.what == 2) win = p.window;
      else for (Id i : d().db.orderOf("")) if (auto t = d().db.get(i)->type; t != EType::XLine && t != EType::Ray && d().db.visible(i)) win.add(d().db.box(i));
      if (win.valid()) {
        double ww = std::max(1e-9, win.hi.x - win.lo.x), wh = std::max(1e-9, win.hi.y - win.lo.y), mm = p.fit ? std::min((j.width - 10) / ww, (j.height - 10) / wh) : 1 / p.scale;
        P2 c = p.centre ? P2{j.width / 2, j.height / 2} : P2{5 + p.offX + ww * mm / 2, 5 + p.offY + wh * mm / 2};
        dl->PushClipRect(a, b, true);
        ImVec2 q0{a.x + float(c.x - ww * mm / 2) * k, b.y - float(c.y + wh * mm / 2) * k}, q1{a.x + float(c.x + ww * mm / 2) * k, b.y - float(c.y - wh * mm / 2) * k};
        dl->PushClipRect(q0, q1, true);
        // A light sketch: enough pieces to see what goes where.
        static std::vector<Piece> sketch;
        static std::uint64_t key = 0;
        static P2 origin;
        const double px = 1 / (mm * k);
        std::uint64_t now = d().db.change() * 131 + std::uint64_t(px * 1e6) + std::uint64_t(cur_) * 17;
        if (now != key) {
          key = now;
          sketch.clear();
          DisplayOptions od;
          od.background = 0xFFFFFF;
          od.pixel = px;
          od.origin = origin = win.center();
          od.clip = win;
          od.plotting = true;
          for (Id i : d().db.orderOf("")) { if (d().db.visible(i) && d().db.box(i).overlaps(win)) display(*d().db.get(i), d().db.tables(), od, sketch); if (sketch.size() > 60000) break; }
        }
        auto at = [&](float x, float y) { return ImVec2(a.x + float(c.x + (origin.x - win.center().x + double(x)) * mm) * k, b.y - float(c.y + (origin.y - win.center().y + double(y)) * mm) * k); };
        for (auto& g : sketch) {
          ImU32 col = p.style == 0 ? g.rgba : IM_COL32(0, 0, 0, 255);
          if (g.width > 0) dl->AddLine(at(g.x0, g.y0), at(g.x1, g.y1), col); else dl->AddQuadFilled(at(g.x0, g.y0), at(g.x1, g.y1), at(g.x2, g.y2), at(g.x3, g.y3), col);
        }
        dl->PopClipRect();
        dl->AddRect(q0, q1, IM_COL32(60, 120, 220, 160));
        dl->PopClipRect();
        ImGui::SetCursorScreenPos({o.x, o.y});
        ImGui::TextDisabled("1:%s", formatLength(1 / mm, 2, 2).c_str());
      }
    } else dl->AddText({a.x + 10, a.y + 10}, IM_COL32(90, 90, 90, 255), "The sheet as you see it");
    ImGui::EndChild();
    static bool show = true;
    if (ImGui::Button("Save PDF...", {120 * ui_, 0})) {
      std::string n = str(u8(d().name).stem()) + (model ? "" : "-" + d().db.space) + ".pdf";
      std::string f = saveFileDialog("Plot to PDF", {{"PDF", {"pdf"}}}, n);
      if (!f.empty()) { if (ending(f) != ".pdf") f += ".pdf"; if (plotPdf(f)) { if (show) openWithSystem(f); plot_ = false; } }
    }
    ImGui::SameLine();
    ImGui::Checkbox("Open it afterwards, to print", &show);
  }
  ImGui::End();
}

// ---- safety copies and settings ------------------------------------------------------------------------------------------

void DraftUi::autosave() {
  const double now = ImGui::GetTime();
  if (prefs_.autosaveMinutes <= 0 || ses().busy() || now - autosaved_ < prefs_.autosaveMinutes * 60.0) return;
  autosaved_ = now;
  fs::path dir = ownFolder() / "safety copies";
  std::error_code ec;
  fs::create_directories(dir, ec);
  for (auto& k : docs_) if (k->dirty()) spill(dir / u8(str(u8(k->name).stem()) + ".akd"), writeDrawing(k->db));
}

void DraftUi::loadPrefs() {
  auto t = slurp(ownFolder() / "draft-settings.txt");
  if (!t) return;
  std::istringstream f(*t);
  std::string k;
  double v;
  auto& p = prefs_;
  while (f >> k >> v) {
    if (k == "osnap") p.osnap = v != 0; else if (k == "ortho") p.ortho = v != 0; else if (k == "polar") p.polar = v != 0; else if (k == "otrack") p.otrack = v != 0; else if (k == "grid") p.grid = v != 0; else if (k == "snap") p.snap = v != 0;
    else if (k == "dyn") p.dyn = v != 0; else if (k == "lwt") p.lwt = v != 0; else if (k == "qp") p.qp = v != 0; else if (k == "snapMask") p.snapMask = unsigned(v); else if (k == "polarStep") p.polarStep = std::clamp(v, 1.0, 90.0);
    else if (k == "gridStep") p.gridStep = v; else if (k == "snapStep") p.snapStep = v; else if (k == "background") p.background = int(v) & 0xFFFFFF; else if (k == "crosshair") p.crosshair = float(std::clamp(v, 2.0, 100.0));
    else if (k == "pickbox") p.pickbox = float(std::clamp(v, 2.0, 20.0)); else if (k == "aperture") p.aperture = float(std::clamp(v, 4.0, 30.0)); else if (k == "gripSize") p.gripSize = float(std::clamp(v, 3.0, 12.0));
    else if (k == "commandLines") p.commandLines = std::clamp(int(v), 1, 20); else if (k == "properties") p.properties = v != 0; else if (k == "ribbon") p.ribbon = v != 0; else if (k == "wheelReverse") p.wheelReverse = v != 0;
    else if (k == "rightClickEnter") p.rightClickEnter = v != 0; else if (k == "autosaveMinutes") p.autosaveMinutes = std::clamp(int(v), 0, 120);
  }
}
void DraftUi::savePrefs() const {
  auto& p = prefs_;
  std::ostringstream o;
  o << "osnap " << p.osnap << "\northo " << p.ortho << "\npolar " << p.polar << "\notrack " << p.otrack << "\ngrid " << p.grid << "\nsnap " << p.snap << "\ndyn " << p.dyn << "\nlwt " << p.lwt << "\nqp " << p.qp << "\nsnapMask " << p.snapMask
    << "\npolarStep " << p.polarStep << "\ngridStep " << p.gridStep << "\nsnapStep " << p.snapStep << "\nbackground " << p.background << "\ncrosshair " << p.crosshair << "\npickbox " << p.pickbox << "\naperture " << p.aperture << "\ngripSize " << p.gripSize
    << "\ncommandLines " << p.commandLines << "\nproperties " << p.properties << "\nribbon " << p.ribbon << "\nwheelReverse " << p.wheelReverse << "\nrightClickEnter " << p.rightClickEnter << "\nautosaveMinutes " << p.autosaveMinutes << "\n";
  spill(ownFolder() / "draft-settings.txt", o.str());
}

}  // namespace ak::app
