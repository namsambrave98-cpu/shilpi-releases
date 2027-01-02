#include "ui.hpp"

#include "icons.hpp"
#include "../tool_text.hpp"
#include "../toolbars.hpp"
#include "../chord.hpp"

#include <akriti/units.hpp>
#include <akriti/version.hpp>

#include "../glass.hpp"
#include "../icon_draw.hpp"
#include "../motion.hpp"
#include <imgui_internal.h>

#include <algorithm>
#include <sstream>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>

namespace ak::app {

using namespace ak::draft;

namespace {
ImU32 kBar = IM_COL32(38, 43, 51, 255), kPanel = IM_COL32(48, 54, 63, 255), kLine = IM_COL32(28, 32, 38, 255);   // thinner on glass
constexpr ImU32 kInk = IM_COL32(222, 227, 233, 255),
                kDim = IM_COL32(150, 158, 168, 255), kAccent = IM_COL32(86, 170, 255, 255), kHover = IM_COL32(70, 82, 98, 255), kOn = IM_COL32(44, 92, 140, 255);
const ImGuiWindowFlags kFixed = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav;

// Paths are UTF-8 here; Windows would read plain text as the old code page.
std::filesystem::path u8path(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::string fromPath(const std::filesystem::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
std::string fileName(const std::string& p) { return fromPath(u8path(p).filename()); }

struct FixedWindow {
  FixedWindow(const char* id, ImVec2 p, ImVec2 s, ImU32 bg, ImVec2 pad = {0, 0}) {
    ImGui::SetNextWindowPos(p);
    ImGui::SetNextWindowSize(s);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1, 1});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);
    beginPinned(id, nullptr, kFixed | ImGuiWindowFlags_NoScrollWithMouse);
  }
  ~FixedWindow() {
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
  }
};
}  // namespace

DraftUi::DraftUi(render::Gpu& gpu, Host host) : gpu_(gpu), host_(std::move(host)), canvas_(gpu) {
  loadPrefs();
  newDrawing();
  setUpNesting();
}

// NEST opens the Nesting screen here; -NEST stays the command-line one.
void DraftUi::setUpNesting() {
  auto& c = draft::Commands::instance();
  if (const draft::Command* old = c.find("NEST"); old && !c.find("-NEST")) {
    draft::Command typed = *old;
    typed.name = "-NEST";
    typed.aliases = {};
    c.add(std::move(typed));
    c.put({"NEST", {"NESTING"}, "Modify", "Open the Nesting screen: parts, sheets, nest, export",
           [](draft::Session& s) -> draft::Task<> {
             s.ui({"nest", "", {}});
             co_return;
           },
           false, true});
  }
  NestingScreen::Host h;
  h.drawing = [this]() -> draft::MemDb& { return d().db; };
  h.selected = [this] { return std::vector<draft::Id>(ses().selection.begin(), ses().selection.end()); };
  h.read = [this](const std::string& path, draft::MemDb& db, std::string& notes) { return readFile(path, db, notes); };
  h.change = [this](const std::string& label, const std::function<void(draft::MemDb&)>& f) {
    settle();
    edit(label, [&] { f(d().db); });
    zoomExtents();
  };
  h.print = [this](const std::string& s) { print(s); };
  h.show = [](const std::string& path) { openWithSystem(path); };
  h.drawingName = [this] { return d().name; };
  nest_.setHost(std::move(h));
}
DraftUi::~DraftUi() = default;

void DraftUi::print(const std::string& s) {
  static const bool echo = std::getenv("AKRITI_ECHO_LOG") != nullptr;
  std::size_t a = 0;
  while (a <= s.size()) {
    std::size_t e = s.find('\n', a);
    log_.push_back(s.substr(a, e == std::string::npos ? std::string::npos : e - a));
    if (echo) std::cout << "draft> " << log_.back() << std::endl;
    if (e == std::string::npos) break;
    a = e + 1;
  }
  while (log_.size() > 4000) log_.pop_front();
  logToEnd_ = true;
}

// Where every button is, one line each, for automated checks (AKRITI_UI_MAP names the file).
static std::string& uiMap() { static std::string s; return s; }
static void mapped(const char* kind, const std::string& id, ImVec2 p, ImVec2 s) {
  static const bool on = std::getenv("AKRITI_UI_MAP") != nullptr;
  if (on) uiMap() += std::string(kind) + "\t" + id + "\t" + std::to_string(int(p.x + s.x / 2)) + "\t" + std::to_string(int(p.y + s.y / 2)) + "\n";
}
static void writeMap() {
  static const char* f = std::getenv("AKRITI_UI_MAP");
  if (!f) return;
  if (FILE* o = std::fopen((std::string(f) + ".part").c_str(), "wb")) {
    std::fwrite(uiMap().data(), 1, uiMap().size(), o);
    std::fclose(o);
    std::rename((std::string(f) + ".part").c_str(), f);
  }
  uiMap().clear();
}

bool DraftUi::resting() const { return !book_ && !nest_.running() && ImGui::GetTime() - active_ > 1.5; }
std::string DraftUi::title() const { return d().name + (dirty(d()) ? " *" : "") + " - " AK_APP_NAME; }
bool DraftUi::dirty() const { for (auto& k : docs_) if (dirty(*k)) return true; return false; }

Drawing* DraftUi::find(std::uint64_t key) {
  for (auto& k : docs_) if (k->key == key) return k.get();
  return nullptr;
}
std::vector<std::uint64_t> DraftUi::drawings() const {
  std::vector<std::uint64_t> out;
  for (auto& k : docs_) out.push_back(k->key);
  return out;
}
void DraftUi::select(std::uint64_t key) {
  for (std::size_t i = 0; i < docs_.size(); ++i)
    if (docs_[i]->key == key && cur_ != int(i)) settle(), leavePort(), cur_ = int(i), hot_.clear();
}
std::uint64_t DraftUi::add(std::unique_ptr<Drawing> k) {
  const std::uint64_t key = k->key;
  docs_.push_back(std::move(k));
  cur_ = int(docs_.size()) - 1;
  hot_.clear();
  return key;
}
std::uint64_t DraftUi::fresh() { newDrawing(); return d().key; }
void DraftUi::remove(std::uint64_t key) {
  for (std::size_t i = 0; i < docs_.size(); ++i)
    if (docs_[i]->key == key) { closeDrawing(int(i)); return; }
}
std::optional<DraftUi::Framing> DraftUi::framing() const {
  if (docs_.empty() || areaSize_.y < 8 || !d().shown().empty() || d().view().fit) return std::nullopt;
  return Framing{d().view().center, d().view().pixel * areaSize_.y, areaSize_.y};
}
void DraftUi::frameTo(P2 center, double height) {
  if (docs_.empty() || areaSize_.y < 8 || !d().shown().empty() || height <= 0) return;
  d().view().center = center;
  d().view().pixel = height / areaSize_.y;
  d().view().fit = false;
}
void DraftUi::settle() {
  if (docs_.empty()) return;
  if (d().aside) d().aside->escape();
  if (ses().busy()) ses().escape();
  hot_.clear();
}
void DraftUi::newDrawing() { add(blank("Drawing" + std::to_string(++untitled_))); }
std::unique_ptr<Drawing> DraftUi::blank(const std::string& name) {
  auto k = std::make_unique<Drawing>([this](const std::string& s) { print(s); });
  k->name = name;
  Tables t;
  t.linetypes = standardLinetypes(true);
  t.textStyles[0].font = "simplex.shx";
  TextStyleDef letters;                                      // of dimensions, as in the model
  letters.name = "Dimensions";
  letters.font = "arial.ttf";
  t.textStyles.push_back(letters);
  t.dimStyles[0].textStyle = letters.name;
  t.luprec = 2;
  t.metric = true;
  LayoutDef a, b;
  b.name = "Layout2";
  t.layouts = {a, b};
  k->db.setTables(t);
  k->saved = k->db.change();
  k->view().center = {210, 148.5};
  k->view().pixel = 420.0 / 1200;
  k->view().fit = false;
  return k;
}

void DraftUi::closeDrawing(int i) {
  if (i < 0 || i >= int(docs_.size())) return;
  docs_.erase(docs_.begin() + i);
  if (docs_.empty()) newDrawing();
  cur_ = std::clamp(cur_ > i ? cur_ - 1 : cur_, 0, int(docs_.size()) - 1);
}

void DraftUi::doUndo(bool redo) {
  if (ses().busy()) {                                      // step back inside the command, or leave it
    if (redo) return;
    bool can = false;
    if (auto* a = ses().ask()) for (auto& k : a->keys) can |= k == "Undo";
    if (can) ses().text("U");
    else ses().escape(), hot_.clear();
    requests();
    return;
  }
  std::string l = redo ? d().db.redoLabel() : d().db.undoLabel();
  if (redo ? d().db.redo() : d().db.undo()) print((redo ? "Redo " : "") + l);
  else print(redo ? "Nothing to redo." : "Everything has been undone.");
  ses().prune();
  hot_.clear();
}

// Looking around and switching aids does not end the command that waits.
bool DraftUi::startAside(const std::string& line) {
  static const std::set<std::string> free{"ZOOM", "PAN", "LAYER", "PROPERTIES", "DSETTINGS", "OPTIONS", "TEXTSCR", "HELP", "CLEANSCREENON", "ORTHO", "SNAP", "GRID", "POLAR", "DYNMODE", "LWDISPLAY", "DIST", "ID", "CAL", "REGEN", "QUICKPROPERTIES"};
  auto* c = Commands::instance().find(line.substr(0, line.find_first_of(" ;")));
  if (!c || c->edits || !free.count(c->name)) return false;
  if (d().aside) d().aside->escape();
  windowing_ = false;
  typed_.clear();
  auto& k = d();
  k.aside = std::make_unique<Session>(k.db, [this](const std::string& s) { print(s); });
  k.aside->cursor = cursor_;
  k.aside->pickRadius = k.session.pickRadius;
  k.aside->relativeInput = k.session.relativeInput;
  const auto gap = line.find(' ');
  k.aside->script(line.substr(0, gap));
  if (gap != std::string::npos && k.aside->busy()) k.aside->script(line.substr(gap + 1));
  requests();
  return true;
}

void DraftUi::run(const std::string& line) {
  if (line.empty()) return;
  if (ses().busy() && startAside(line)) return;
  typed_.clear();
  if (d().aside) d().aside->escape();
  if (ses().busy()) ses().escape();
  hot_.clear();
  std::string first = line.substr(0, line.find_first_of(" ;"));
  if (auto* c = Commands::instance().find(first)) {
    print("Command: " + c->name);
    std::erase(recent_, c->name);
    recent_.insert(recent_.begin(), c->name);
    if (recent_.size() > 10) recent_.pop_back();
  }
  ses().cursor = cursor_;
  ahead_.clear();
  if (line[0] == '(' || line[0] == '!') { ses().text(line); requests(); return; }
  const auto star = line.find(" *");
  const std::string now = line.substr(0, star);
  const auto gap = now.find(' ');
  ses().script(now.substr(0, gap));
  if (gap != std::string::npos && ses().busy()) ses().script(now.substr(gap + 1));   // options only while the command runs
  if (star != std::string::npos) {
    std::istringstream rest(line.substr(star + 1));
    for (std::string w; rest >> w;) ahead_.push_back(w);
    aheadPrompt_ = ses().prompt();
  }
  requests();
}
void DraftUi::answerAhead() {
  while (!ahead_.empty()) {
    if (!ses().busy()) { ahead_.clear(); return; }
    if (ahead_.front() == "*") {
      if (ses().prompt() == aheadPrompt_) return;
      ahead_.pop_front();
      aheadPrompt_ = ses().prompt();                        // another star waits for the answer after this one
      continue;
    }
    ses().text(ahead_.front());
    ahead_.pop_front();
    aheadPrompt_ = ses().prompt();
    requests();
  }
}

void DraftUi::requests() {
  std::vector<UiRequest> r;
  for (Session* s : {d().aside.get(), &d().session}) if (s) {
    r.insert(r.end(), s->requests.begin(), s->requests.end());
    s->requests.clear();
  }
  for (auto& q : r) request(q);
}

void DraftUi::request(const UiRequest& r) {
  const std::string& w = r.what;
  auto flip = [](bool& b) { b = !b; };
  if (w == "zoomextents") zoomExtents();
  else if (w == "nest") nest_.show();
  else if (w == "zoomall") {
    zoomExtents();
    if (d().db.space.empty()) {                            // the limits as well
      auto& t = d().db.tables();
      Box2 b;
      b.add(t.limLo);
      b.add(t.limHi);
      for (Id i : d().db.order()) if (auto ty = d().db.get(i)->type; ty != EType::XLine && ty != EType::Ray && d().db.visible(i)) b.add(d().db.box(i));
      zoomTo(b);
    }
  }
  else if (w == "zoomwindow" && r.pts.size() > 1) { remember(); zoomPoints({r.pts[0], r.pts[1]}, 1); }
  else if (w == "zoomprevious") {
    if (!d().back.empty()) { d().port.id = 0; d().db.space = d().back.back().first; d().view() = d().back.back().second; d().back.pop_back(); }
    else print("No previous view saved.");
  } else if (w == "zoomscale") {
    std::string s = lower(r.arg);
    double f = std::atof(s.c_str());
    if (f > 0) { remember(); d().view().pixel /= f; }
  } else if (w == "zoomcenter" && !r.pts.empty()) {
    remember();
    d().view().center = r.pts[0];
    std::string s = lower(r.arg);
    double f = std::atof(s.c_str());
    if (f > 0) d().view().pixel = s.back() == 'x' ? d().view().pixel / f : f / std::max(1.f, areaSize_.y);
  } else if (w == "pan" && r.pts.size() > 1) d().view().center = d().view().center + (r.pts[0] - r.pts[1]);
  else if (w == "regen") { d().db.updateFields(true); d().model.invalidate(); d().sheet.paper.invalidate(); d().sheet.ports.clear(); canvas_.forgetPictures(); }
  else if (w == "clean") flip(clean_);
  else if (w == "properties") flip(prefs_.properties);
  else if (w == "layers") flip(layers_);
  else if (w == "dsettings") dsettings_ = true;
  else if (w == "dimstyle") dimstyle_ = true;
  else if (w == "style") style_ = true;
  else if (w == "linetype") linetype_ = true;
  else if (w == "options") host_.options();
  else if (w == "units") units_ = true;
  else if (w == "ptype") ptype_ = true;
  else if (w == "table") table_ = true;
  else if (w == "pagesetup") pagesetup_ = true;
  else if (w == "sheettemplate") templates_.open = templates_.front = true;
  else if (w == "qselect") qselect_ = true;
  else if (w == "textscr") flip(textscr_);
  else if (w == "help") help_ = true;
  else if (w == "new") newDrawing();
  else if (w == "open") openDialog();
  else if (w == "save") save(false);
  else if (w == "saveas") save(true);
  else if (w == "close") host_.close(d().key);
  else if (w == "plot") plot_ = true;
  else if (w == "plotall") {
    if (d().db.space.empty() && !d().db.tables().layouts.empty()) request({"space", d().db.tables().layouts[0].name, {}});
    plotSet_.what = 3;
    plot_ = true;
  } else if (w == "run") run(r.arg);
  else if (w == "wblock") writeBlock();
  else if (w == "script") runScript();
  else if (w == "scriptfile") playScript(r.arg);
  else if (w == "appload") flip(routines_);
  else if (w == "message") messages_.push_back(r.arg);
  else if (w == "toggle") {
    struct { const char* n; bool* v; const char* s; } all[] = {{"ortho", &prefs_.ortho, "Ortho"}, {"snap", &prefs_.snap, "Snap"}, {"grid", &prefs_.grid, "Grid"}, {"polar", &prefs_.polar, "Polar"}, {"dyn", &prefs_.dyn, "Dynamic input"}, {"lwt", &prefs_.lwt, "Line weights"}, {"qp", &prefs_.qp, "Quick properties"}};
    for (auto& a : all) if (r.arg == a.n) { flip(*a.v); print(std::string("<") + a.s + (*a.v ? " on>" : " off>")); }
    if (r.arg == "ortho" && prefs_.ortho) prefs_.polar = false;
    if (r.arg == "polar" && prefs_.polar) prefs_.ortho = false;
  }
  else if (w == "undo") doUndo(false);
  else if (w == "redo") doUndo(true);
  else if (w == "quit") { host_.quit(); }
  else if (w == "xattach") attachXref(r.arg == "overlay");
  else if (w == "field") field_.open = true;
  else if (w == "sheetset") { if (r.arg.empty()) flip(sheets_); else sheets_ = true; if (r.arg == "new") newSet(); if (r.arg == "open") openSet(""); }
  else if (w == "parameters") flip(parameters_);
  else if (w == "rules") { flip(prefs_.rules); rulesKey_ = 0; print(prefs_.rules ? "Constraint signs are shown." : "Constraint signs are hidden."); }
  else if (w == "learnt") keepWords();
  else if (w == "lookat" && r.pts.size() > 1) {            // bring it into view, close enough to read
    auto& v = d().view();
    const double wide = areaSize_.x * v.pixel, high = areaSize_.y * v.pixel;
    const P2 a = v.toEye(r.pts[0] - v.center), b = v.toEye(r.pts[1] - v.center);
    const double most = std::max({std::fabs(a.x), std::fabs(b.x)}) * 2, tall = std::max(std::fabs(a.y), std::fabs(b.y)) * 2;
    if (most > wide * 0.9 || tall > high * 0.9 || dist(r.pts[0], r.pts[1]) < wide / 40) { remember(); zoomPoints({r.pts[0], r.pts[1]}, 5); }
  }
  else if (w == "pdfattach") choosePdf("", false);
  else if (w == "pdfimport") choosePdf("", true);
  else if (w == "pdfobjects") pdfInPlace(Id(std::strtoull(r.arg.c_str() + 5, nullptr, 10)), r.arg[0] == 'k');
  else if (w == "xref") flip(refs_);
  else if (w == "xreload") { if (loadXref(d(), r.arg)) print("\"" + r.arg + "\" loaded."); }
  else if (w == "image") attachPicture();
  else if (w == "recover") {
    const auto n = docs_.size();
    const std::string was = d().path;
    openDialog();
    if (docs_.size() != n || d().path != was) run("AUDIT Yes");
  } else if (w == "plan") {
    if (d().port) if (auto* e = d().db.get(d().port.id); e && e->closed) { print("The view in this viewport is locked."); return; }
    remember();
    d().view().angle = std::remainder(ses().num["plan"], 2 * kPi);
    if (std::fabs(d().view().angle) < 1e-12) d().view().angle = 0;
    zoomExtents();
    syncPort();
  } else if (w == "sysvars") sysvars_ = true;
  else if (w == "adcenter") flip(center_);
  else if (w == "palettes") flip(palettes_);
  else if (w == "compare") compareWith();
  else if (w == "savelist") keepText(r.arg, false);
  else if (w == "savescript") keepText(r.arg, true);
  else if (w == "saveprefs") savePrefs();
  else if (w == "views") viewlist_ = true;
  else if (w == "viewsave") {
    auto& v = d().view();
    ViewDef k{r.arg, d().db.space, v.center, double(areaSize_.x) * v.pixel, double(areaSize_.y) * v.pixel, v.angle == 0 ? 0 : -v.angle};
    if (r.pts.size() > 1) { const P2 h = v.toEye(r.pts[1] - r.pts[0]); k.center = (r.pts[0] + r.pts[1]) * 0.5; k.width = std::fabs(h.x), k.height = std::fabs(h.y); }
    changeTables("View", [&](Tables& t) { std::erase_if(t.views, [&](auto& q) { return sameName(q.name, r.arg); }); t.views.push_back(k); });
    print("View \"" + r.arg + "\" saved.");
  } else if (w == "viewgo") {
    for (auto k : d().db.tables().views) if (sameName(k.name, r.arg)) {
      if (!(d().port && k.space.empty()) && k.space != d().shown()) request({"space", k.space, {}});
      remember();
      auto& v = d().view();
      v.angle = k.angle == 0 ? 0 : -k.angle;
      v.fit = false;
      const P2 a = v.toPlan({k.width / 2, k.height / 2}), b = v.toPlan({k.width / 2, -k.height / 2});
      zoomPoints({k.center + a, k.center - a, k.center + b, k.center - b}, 1);
      syncPort();
    }
  } else if (w == "mspace") {
    if (d().shown().empty()) print("This only works on a sheet, not in the Model tab.");
    else if (!d().port) enterPort(0);
  } else if (w == "pspace") {
    if (d().shown().empty()) print("This only works on a sheet, not in the Model tab.");
    leavePort();
  }
  else if (w == "space") {
    d().port.id = 0;
    d().db.space = r.arg;
    ses().selection.clear();
    if (!r.arg.empty()) ensureLayout();
  }
}

// ---- frame ----------------------------------------------------------------------------------------------------

void DraftUi::ground(float solid) {
  for (ImU32* c : {&kBar, &kPanel, &kLine}) *c = (*c & ~IM_COL32_A_MASK) | (ImU32(solid * 255) << IM_COL32_A_SHIFT);
}

void DraftUi::frame() {
  if (!docs_.empty()) for (auto& k : docs_) if (k->aside && !k->aside->busy()) k->aside.reset();
  // Boxes that take lengths (properties, styles) accept a unit, as the command line does.
  struct Unit {
    double was;
    ~Unit() { draft::setLengthUnit(was); }
  } unit{draft::setLengthUnit(docs_.empty() ? 0 : unitToMm(units::drawingUnit(d().db.tables().insunits)))};
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;     // Space and arrows belong to the command line
  ui_ = ImGui::GetFontSize() / 17.0f;
  bool live = io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || io.MouseWheel != 0 || io.InputQueueCharacters.Size > 0 || ImGui::IsAnyMouseDown() || active_ == 0;
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !live; ++k) live = ImGui::IsKeyDown(ImGuiKey(k));
  if (live || seen_ != d().db.change()) active_ = ImGui::GetTime();
  seen_ = d().db.change();
  const float s = ui_;
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3 * s);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6 * s, 4 * s});
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
  ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(92, 102, 116, 110));
  ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 110));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kHover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, kOn);
  ImGui::PushStyleColor(ImGuiCol_Header, kOn);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kHover);
  ImGui::PushStyleColor(ImGuiCol_Tab, kBar);
  ImGui::PushStyleColor(ImGuiCol_TabSelected, kOn);
  ImGui::PushStyleColor(ImGuiCol_TabHovered, kHover);
  ImGui::PushStyleColor(ImGuiCol_CheckMark, kAccent);
  ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(44, 50, 59, 252));
  ImGui::PushStyleColor(ImGuiCol_TitleBgActive, IM_COL32(36, 62, 92, 255));
  ImGui::PushStyleColor(ImGuiCol_TitleBg, IM_COL32(36, 48, 64, 255));

  writeMap();
  if (!started_) {                                         // routines that load with the program
    started_ = true;
    if (auto t = readText(ownFile("routines.txt"))) for (auto& [p, start] : Scripts::read(*t)) if (start) loadRoutine(p, true);
  }
  syncPort();
  if (!d().db.notice.empty()) print(d().db.notice), d().db.notice.clear();
  if (const std::string& f = d().path.empty() ? d().name : d().path; d().db.file != f) {   // opened, or saved under a new name
    const bool clean = !d().dirty();
    d().db.file = f;
    if (d().db.updateFields(true) && clean) d().saved = d().db.change();
  }
  if (auto& sp = d().db.space; !sp.empty()) {              // undoing can take the sheet away
    bool there = false;
    for (auto& l : d().db.tables().layouts) there |= l.name == sp;
    if (!there) sp.clear(), ses().selection.clear(), hot_.clear();
  }
  if (nest_.open()) {                                      // the Nesting screen has the whole window and the keys
    active_ = ImGui::GetTime();
    nest_.frame(vp->WorkPos, vp->WorkSize, ui_);
    autosave();
    ImGui::PopStyleColor(13);
    ImGui::PopStyleVar(3);
    return;
  }
  keys();
  answerAhead();
  ImVec2 o = vp->WorkPos, f = vp->WorkSize;
  float y = o.y;
  if (!clean_) {
    quickBar({o.x, y}, {f.x, 30 * s});
    y += 30 * s;
    const float rh = prefs_.ribbon ? (named_ ? 128 : 122) * s : 24 * s;
    ribbon({o.x, y}, {f.x, rh});
    y += rh;
  }
  const float tab = 24 * s, status = 26 * s, line = ImGui::GetTextLineHeight() + 2 * s;
  const float cmd = line * float(prefs_.commandLines) + 10 * s;
  const float bottom = o.y + f.y - (clean_ ? 0 : status) - cmd;
  float x = o.x, end = o.x + f.x;
  if (named_ && !clean_ && prefs_.drawTools) {             // what draws on the left, as on the 3D screen
    const float w = std::floor(prefs_.drawWidth * s);
    drawColumn({x, y}, {w, bottom - y});
    x += w;
  }
  if (prefs_.properties && !clean_) {
    const float pw = 250 * s;
    properties({named_ ? end - pw : x, y}, {pw, bottom - y});
    named_ ? end -= pw : x += pw;
  }
  fileTabs({x, y}, {end - x, tab});
  drawingArea({x, y + tab}, {end - x, bottom - y - 2 * tab});
  spaceTabs({x, bottom - tab}, {end - x, tab});
  commandLine({o.x, bottom}, {f.x, cmd});
  if (!clean_) statusBar({o.x, o.y + f.y - status}, {f.x, status});
  windows();
  requests();
  autosave();
  ImGui::PopStyleColor(13);
  ImGui::PopStyleVar(3);
}

// ---- buttons ----------------------------------------------------------------------------------------------------

// style 0: icon only, 1: icon over a label, 2: icon beside a label
bool DraftUi::iconButton(const char* id, const char* icon, const char* label, ImVec2 size, bool on, const std::string& tip, int style) {
  ImGui::PushID(id);
  ImVec2 p = ImGui::GetCursorScreenPos();
  bool hit = ImGui::InvisibleButton("b", size);
  mapped("button", std::string(id) + "\t" + label, p, size);
  bool over = ImGui::IsItemHovered();
  auto* dl = ImGui::GetWindowDrawList();
  if (over || on) dl->AddRectFilled(p, {p.x + size.x, p.y + size.y}, ImGui::IsItemActive() ? kOn : on ? kOn : kHover, 3 * ui_);
  if (style == 1) {
    float is = 30 * ui_;
    drawIcon(dl, icon, {p.x + (size.x - is) / 2, p.y + 4 * ui_}, is, kInk, kAccent);
    ImVec2 t = ImGui::CalcTextSize(label);
    dl->AddText({p.x + (size.x - t.x) / 2, p.y + 38 * ui_}, kInk, label);
  } else {
    float is = std::min(size.y - 4 * ui_, 18 * ui_);
    float x = style == 2 ? p.x + 3 * ui_ : p.x + (size.x - is) / 2;
    drawIcon(dl, icon, {x, p.y + (size.y - is) / 2}, is, kInk, kAccent);
    if (style == 2) dl->AddText({p.x + is + 8 * ui_, p.y + (size.y - ImGui::GetFontSize()) / 2}, kInk, label);
  }
  if (over && !tip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tip.c_str());
  ImGui::PopID();
  return hit;
}

// The same as on the 3D screen: a tile with its name below, or a row with its name beside; a small triangle opens
// the relatives.
void DraftUi::namedButton(const Button& b, ImVec2 size, bool tile, float icon, bool bare) {
  const float u = ui_;
  const ImVec2 p = ImGui::GetCursorScreenPos(), m = ImGui::GetIO().MousePos;
  auto* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(b.cmd);
  ImGui::PushID(b.label);
  const bool hit = ImGui::InvisibleButton("b", size), over = ImGui::IsItemHovered(), kin = !b.more.empty();
  mapped("button", std::string(b.cmd) + "\t" + b.label, p, size);
  const ImVec4 spot = tile ? ImVec4{p.x + (size.x + icon) / 2, p.y, p.x + size.x, p.y + icon + 4 * u} : ImVec4{p.x + size.x - 15 * u, p.y, p.x + size.x, p.y + size.y};
  if (kin) mapped("more", std::string(b.cmd) + "\t" + b.label, {spot.x, spot.y}, {spot.z - spot.x, spot.w - spot.y});
  const bool corner = kin && over && m.x >= spot.x && m.y >= spot.y && m.y < spot.w;
  const float warm = motion::ease(ImGui::GetID("warm"), over || ImGui::IsPopupOpen("drop") ? 1.f : 0.f, 0.1f);
  const ImU32 under = ImGui::IsItemActive() ? kOn : kHover;
  if (warm > 0.01f) dl->AddRectFilled(p, {p.x + size.x, p.y + size.y}, (under & ~IM_COL32_A_MASK) | (ImU32(255 * warm) << IM_COL32_A_SHIFT), 4 * u);
  const ImVec2 middle = tile ? ImVec2{p.x + size.x / 2, p.y + (bare ? size.y / 2 : 4 * u + icon / 2)} : ImVec2{p.x + 4 * u + icon / 2, p.y + size.y / 2};
  const art::Zoom zoom(motion::dock(middle, tile ? size : ImVec2{size.x * 0.9f, size.y * 0.8f}, tile ? 0.32f : 0.2f, ImGui::IsItemActive()), {0.5f, tile && !bare ? 0.8f : 0.5f});
  if (corner) dl->AddRectFilled({spot.x, spot.y}, {spot.z, spot.w}, kOn, 3 * u);
  if (bare) drawIcon(dl, b.icon, {p.x + (size.x - icon) / 2, p.y + (size.y - icon) / 2}, icon, kInk, kAccent);
  else if (tile) {
    drawIcon(dl, b.icon, {p.x + (size.x - icon) / 2, p.y + 4 * u}, icon, kInk, kAccent);
    nameBelow(dl, b.label, {p.x + size.x / 2, p.y + icon + 6 * u}, size.x, kInk);
  } else {
    drawIcon(dl, b.icon, {p.x + 4 * u, p.y + (size.y - icon) / 2}, icon, kInk, kAccent);
    nameBeside(dl, b.label, {p.x + icon + 9 * u, p.y + size.y / 2}, p.x + size.x, kInk);
  }
  if (kin) {
    const ImVec2 c = tile ? ImVec2{std::min(p.x + (size.x + icon) / 2 + 6 * u, p.x + size.x - 4 * u), p.y + 4 * u + icon / 2} : ImVec2{p.x + size.x - 8 * u, p.y + size.y / 2};
    dl->AddTriangleFilled({c.x - 3 * u, c.y - 1.5f * u}, {c.x + 3 * u, c.y - 1.5f * u}, {c.x, c.y + 2 * u}, kDim);
  }
  if (over && (!corner || bare) && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
    std::string tip = b.label;
    const std::string cmd = b.cmd;
    if (auto* c = Commands::instance().find(cmd.substr(0, cmd.find(' ')))) {
      tip += "\n" + c->help + "\nCommand: " + c->name;
      if (!c->aliases.empty()) tip += " (" + c->aliases[0] + ")";
    }
    tipBeside();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8 * u, 6 * u});
    ImGui::SetTooltip("%s", tip.c_str());
    ImGui::PopStyleVar();
  }
  if (hit && corner) ImGui::OpenPopup("drop");
  else if (hit) ++ran_, run(b.cmd);
  if (kin) {
    const ImVec2 screen = ImGui::GetMainViewport()->WorkSize;
    const bool beside = p.x < 260 * u && p.y > 158 * u, right = p.x > screen.x * 0.6f;
    ImGui::SetNextWindowPos(beside ? ImVec2{p.x + size.x + 2 * u, p.y} : ImVec2{right ? p.x + size.x : p.x, p.y + size.y + u}, 0, {right ? 1.f : 0.f, 0});
    namedList("drop", b.more, nullptr);
  }
  ImGui::PopID();
  ImGui::PopID();
}

// A list with names in a popup; running one closes it.
void DraftUi::namedList(const char* popup, const std::vector<Button>& list, const char* title) {
  const float u = ui_, row = 28 * u;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * u, 6 * u});
  if (ImGui::BeginPopup(popup, ImGuiWindowFlags_NoMove)) {
    if (title) ImGui::TextDisabled("%s", title);
    float wide = 90 * u;
    for (auto& k : list) wide = std::max(wide, nameWidth(k.label));
    const std::size_t high = std::max<std::size_t>(12, (list.size() + 1) / 2);
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const int before = ran_;
    for (std::size_t i = 0; i < list.size(); ++i) {
      ImGui::SetCursorScreenPos({o.x + float(i / high) * (wide + 52 * u), o.y + float(i % high) * row});
      namedButton(list[i], {wide + 48 * u, row}, false, 20 * u);
    }
    if (ran_ != before) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
}

void DraftUi::toolButton(const Button& b, ImVec2 size, int style) {
  std::string tip = b.label;
  std::string cmd = b.cmd;
  if (auto* c = Commands::instance().find(cmd.substr(0, cmd.find(' ')))) {
    tip += "\n" + c->help + "\nCommand: " + c->name;
    if (!c->aliases.empty()) tip += " (" + c->aliases[0] + ")";
  }
  const float arrow = b.more.empty() ? 0 : 11 * ui_;
  if (style == 1 && arrow > 0) {
    // The drop-down sits under the big button.
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    if (iconButton(b.cmd, b.icon, b.label, {size.x, size.y - 14 * ui_}, false, tip, 1)) run(cmd);
    ImGui::SetCursorScreenPos({p.x, p.y + size.y - 14 * ui_});
    ImGui::PushID(b.cmd);
    if (ImGui::InvisibleButton("more", {size.x, 14 * ui_})) ImGui::OpenPopup("drop");
    mapped("more", std::string(b.cmd) + "\t" + b.label, {p.x, p.y + size.y - 14 * ui_}, {size.x, 14 * ui_});
    bool over = ImGui::IsItemHovered();
    auto* dl = ImGui::GetWindowDrawList();
    if (over) dl->AddRectFilled({p.x, p.y + size.y - 14 * ui_}, {p.x + size.x, p.y + size.y}, kHover, 3 * ui_);
    ImVec2 m{p.x + size.x / 2, p.y + size.y - 7 * ui_};
    dl->AddTriangleFilled({m.x - 4 * ui_, m.y - 2 * ui_}, {m.x + 4 * ui_, m.y - 2 * ui_}, {m.x, m.y + 3 * ui_}, kDim);
  } else {
    ImGui::BeginGroup();
    if (iconButton(b.cmd, b.icon, b.label, {size.x - arrow, size.y}, false, tip, style)) run(cmd);
    ImGui::PushID(b.cmd);
    if (arrow > 0) {
      ImGui::SameLine(0, 0);
      ImVec2 p = ImGui::GetCursorScreenPos();
      if (ImGui::InvisibleButton("more", {arrow, size.y})) ImGui::OpenPopup("drop");
      mapped("more", std::string(b.cmd) + "\t" + b.label, p, {arrow, size.y});
      auto* dl = ImGui::GetWindowDrawList();
      if (ImGui::IsItemHovered()) dl->AddRectFilled(p, {p.x + arrow, p.y + size.y}, kHover, 3 * ui_);
      ImVec2 m{p.x + arrow / 2, p.y + size.y / 2};
      dl->AddTriangleFilled({m.x - 3 * ui_, m.y - 2 * ui_}, {m.x + 3 * ui_, m.y - 2 * ui_}, {m.x, m.y + 2.5f * ui_}, kDim);
    }
  }
  if (!b.more.empty()) {
    if (ImGui::BeginPopup("drop")) {
      float wide = 150 * ui_;
      for (auto& k : b.more) wide = std::max(wide, ImGui::CalcTextSize(k.label).x + 40 * ui_);
      for (auto& k : b.more) {
        ImGui::PushID(k.label);
        if (iconButton("i", k.icon, k.label, {wide, 24 * ui_}, false, "", 2)) { run(k.cmd); ImGui::CloseCurrentPopup(); }
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
  }
  ImGui::PopID();
  ImGui::EndGroup();
}

void DraftUi::quickBar(ImVec2 p, ImVec2 size) {
  FixedWindow w("##quick", p, size, kLine, {6 * ui_, 3 * ui_});
  const ImVec2 b{24 * ui_, 24 * ui_};
  auto* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos({p.x + 6 * ui_, p.y + 3 * ui_});
  if (ImGui::Button(AK_APP_NAME)) ImGui::OpenPopup("appmenu");
  if (ImGui::BeginPopup("appmenu")) {
    if (ImGui::MenuItem("New", "Ctrl+N")) run("NEW");
    if (ImGui::MenuItem("Open...", "Ctrl+O")) run("OPEN");
    if (ImGui::MenuItem("Save", "Ctrl+S")) run("QSAVE");
    if (ImGui::MenuItem("Save as...", "Ctrl+Shift+S")) run("SAVEAS");
    ImGui::Separator();
    if (ImGui::MenuItem("Plot or PDF...", "Ctrl+P")) run("PLOT");
    if (ImGui::MenuItem("Close drawing")) run("CLOSE");
    ImGui::Separator();
    if (ImGui::MenuItem("Units...")) units_ = true;
    if (ImGui::MenuItem("Purge unused")) run("PURGE All");
    if (ImGui::MenuItem("Settings...")) host_.options();
    if (ImGui::MenuItem("Commands", "F1")) help_ = true;
    ImGui::Separator();
    if (ImGui::MenuItem("Check for updates...") && host_.updates) host_.updates();
    if (ImGui::MenuItem("Quit", "Ctrl+Q")) run("QUIT");
    ImGui::EndPopup();
  }
  const Button q[] = {{"NEW", "New (Ctrl+N)", "NEW", {}}, {"OPEN", "Open (Ctrl+O)", "OPEN", {}}, {"SAVE", "Save (Ctrl+S)", "QSAVE", {}}, {"SAVEAS", "Save as", "SAVEAS", {}},
                      {"PLOT", "Plot or PDF (Ctrl+P)", "PLOT", {}}};
  for (auto& k : q) { ImGui::SameLine(0, 2 * ui_); if (iconButton(k.cmd, k.icon, "", b, false, k.label, 0)) run(k.cmd); }
  ImGui::SameLine(0, 8 * ui_);
  if (iconButton("u", "UNDO", "", b, false, "Undo (Ctrl+Z)", 0)) doUndo(false);
  ImGui::SameLine(0, 2 * ui_);
  if (iconButton("r", "REDO", "", b, false, "Redo (Ctrl+Y)", 0)) doUndo(true);
  // Persona switch on the right.
  const char* names[] = {"Draft 2D", "Model 3D", "Structural", "BIM", "Sketch"};
  const ImVec4 cols[] = {{0.26f, 0.48f, 0.80f, 1}, {0.84f, 0.50f, 0.18f, 1}, {0.38f, 0.52f, 0.66f, 1}, {0.30f, 0.62f, 0.38f, 1}, {0.55f, 0.40f, 0.75f, 1}};
  float x = p.x + size.x - 5 * 84 * ui_ - 8 * ui_;
  for (int i = 0; i < 5; ++i) {
    ImGui::SetCursorScreenPos({x + float(i) * 84 * ui_, p.y + 3 * ui_});
    ImGui::PushStyleColor(ImGuiCol_Button, i == 0 ? cols[i] : ImVec4(0.24f, 0.27f, 0.31f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, cols[i]);
    if (ImGui::Button(names[i], {82 * ui_, 24 * ui_})) { if (i == 1) host_.toModel(); if (i == 2) host_.toStructural(); if (i == 3) host_.toBim(); if (i == 4) host_.toSketch(); }
    ImGui::PopStyleColor(2);
  }
  const float freeze = ImGui::CalcTextSize("Sketch on view").x + 18 * ui_;  // as wide as its words
  ImGui::SetCursorScreenPos({x - 64 * ui_ - freeze, p.y + 3 * ui_});
  if (ImGui::Button("Sketch on view", {freeze, 24 * ui_})) host_.sketchView();
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Freeze this view and draw over it in Sketch");
  ImGui::SetCursorScreenPos({x - 63 * ui_, p.y + 3 * ui_});
  if (ImGui::ArrowButton("##grab", ImGuiDir_Down)) host_.sketchChoices({x - 39 * ui_, p.y + 27 * ui_});
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Choose the size or a frame to freeze");
  ImGui::SetCursorScreenPos({x - 32 * ui_, p.y + 3 * ui_});
  if (iconButton("gear", "OPTIONS", "", {24 * ui_, 24 * ui_}, false, "Options: settings, keys, short names", 0)) host_.options();
  std::string t = (dirty(d()) ? d().name + " *" : d().name);
  ImVec2 ts = ImGui::CalcTextSize(t.c_str());
  dl->AddText({p.x + (size.x - ts.x) / 2, p.y + (size.y - ts.y) / 2}, kDim, t.c_str());
}

// ---- ribbon -----------------------------------------------------------------------------------------------------

const std::vector<DraftUi::Panel>& DraftUi::panels(int tab) {
  static const std::vector<Button> circles{{"CIRCLE", "Centre, radius", "CIRCLE", {}}, {"CIRCLE", "Centre, diameter", "CIRCLE * D", {}}, {"CIRCLE", "2 points", "CIRCLE 2P", {}}, {"CIRCLE", "3 points", "CIRCLE 3P", {}},
                                           {"CIRCLE", "Tangent, tangent, radius", "CIRCLE T", {}}, {"CIRCLE", "Tangent, tangent, tangent", "CIRCLE TTT", {}}};
  static const std::vector<Button> arcs{{"ARC", "3 points", "ARC", {}}, {"ARC", "Start, centre, end", "ARC * C", {}}, {"ARC", "Start, centre, angle", "ARC * C * A", {}}, {"ARC", "Start, centre, length", "ARC * C * L", {}},
      {"ARC", "Start, end, angle", "ARC * E * A", {}}, {"ARC", "Start, end, direction", "ARC * E * D", {}}, {"ARC", "Start, end, radius", "ARC * E * R", {}},
      {"ARC", "Centre, start, end", "ARC C", {}}, {"ARC", "Centre, start, angle", "ARC C * * A", {}}, {"ARC", "Centre, start, length", "ARC C * * L", {}}, {"ARC", "Go on from the last", "ARC ;", {}}};
  static const std::vector<Button> dims{{"DIMLINEAR", "Linear", "DIMLINEAR", {}}, {"DIMALIGNED", "Aligned", "DIMALIGNED", {}}, {"DIMROTATED", "Rotated", "DIMROTATED", {}}, {"DIMANGULAR", "Angular", "DIMANGULAR", {}}, {"DIMARC", "Arc length", "DIMARC", {}},
      {"DIMRADIUS", "Radius", "DIMRADIUS", {}}, {"DIMDIAMETER", "Diameter", "DIMDIAMETER", {}}, {"DIMORDINATE", "Ordinate", "DIMORDINATE", {}}, {"DIMBASELINE", "Baseline", "DIMBASELINE", {}}, {"DIMCONTINUE", "Continue", "DIMCONTINUE", {}}};
  static const std::vector<Button> arrays{{"ARRAY", "Rectangular array", "ARRAYRECT", {}}, {"ARRAYPOLAR", "Polar array", "ARRAYPOLAR", {}}, {"MEASURE", "Path array", "ARRAYPATH", {}}};
  static const std::vector<Button> measures{{"DIST", "Distance", "DIST", {}}, {"AREA", "Area", "AREA", {}}, {"ID", "Point coordinates", "ID", {}}, {"LIST", "List", "LIST", {}}, {"DIMRADIUS", "Radius", "MEASUREGEOM R", {}}, {"DIMANGULAR", "Angle", "MEASUREGEOM A", {}}};
  static const std::vector<Button> layerMore{{"LAYER", "All layers", "LAYER", {}}, {"LAYON", "Turn all on", "LAYON", {}}, {"LAYISO", "Undo isolate", "LAYUNISO", {}}, {"LAYTHW", "Thaw all", "LAYTHW", {}}, {"LAYULK", "Unlock", "LAYULK", {}},
                                             {"MOVE", "Move to the current layer", "LAYCUR", {}}, {"COPY", "Copy to another layer", "COPYTOLAYER", {}}};
  static const std::vector<Panel> home{
      {"Draw", {{"LINE", "Line", "LINE", {}}, {"PLINE", "Polyline", "PLINE", {}}, {"CIRCLE", "Circle", "CIRCLE", circles}, {"ARC", "Arc", "ARC", arcs}},
       {{"RECTANG", "Rectangle", "RECTANG", {{"RECTANG", "Rectangle", "RECTANG", {}}, {"POLYGON", "Polygon", "POLYGON", {}}}}, {"ELLIPSE", "Ellipse", "ELLIPSE", {{"ELLIPSE", "Centre", "ELLIPSE C", {}}, {"ELLIPSE", "Axis, end", "ELLIPSE", {}}, {"ELLIPSE", "Elliptical arc", "ELLIPSE A", {}}}},
        {"HATCH", "Hatch", "HATCH", {{"HATCH", "Hatch", "HATCH", {}}, {"GRADIENT", "Gradient", "GRADIENT", {}}, {"HATCHEDIT", "Edit a hatch", "HATCHEDIT", {}}, {"BOUNDARY", "Boundary", "BOUNDARY", {}}, {"REGION", "Region", "REGION", {}}}}, {"SPLINE", "Spline", "SPLINE", {}}, {"XLINE", "Construction line", "XLINE", {}}, {"MLINE", "Double line", "MLINE", {{"MLINE", "Double line", "MLINE", {}}, {"OPTIONS", "Double line styles", "MLSTYLE", {}}}}, {"RAY", "Ray", "RAY", {}},
        {"POINT", "Point", "POINT", {}}, {"DIVIDE", "Divide", "DIVIDE", {}}, {"MEASURE", "Measure along", "MEASURE", {}}, {"REVCLOUD", "Revision cloud", "REVCLOUD", {}}, {"DONUT", "Donut", "DONUT", {}}, {"WIPEOUT", "Wipeout", "WIPEOUT", {}}}},
      {"Modify", {}, {{"MOVE", "Move", "MOVE", {}}, {"COPY", "Copy", "COPY", {}}, {"STRETCH", "Stretch", "STRETCH", {}}, {"ROTATE", "Rotate", "ROTATE", {}}, {"MIRROR", "Mirror", "MIRROR", {}}, {"SCALE", "Scale", "SCALE", {}},
        {"TRIM", "Trim", "TRIM", {{"TRIM", "Trim", "TRIM", {}}, {"EXTEND", "Extend", "EXTEND", {}}}}, {"FILLET", "Fillet", "FILLET", {{"FILLET", "Fillet", "FILLET", {}}, {"CHAMFER", "Chamfer", "CHAMFER", {}}}}, {"ARRAY", "Array", "ARRAY", arrays},
        {"ERASE", "Erase", "ERASE", {}}, {"EXPLODE", "Explode", "EXPLODE", {}}, {"OFFSET", "Offset", "OFFSET", {}}}, true},
      {"Edit", {}, {{"BREAK", "Break", "BREAK", {}}, {"BREAKATPOINT", "Break at point", "BREAKATPOINT", {}}, {"JOIN", "Join", "JOIN", {}}, {"LENGTHEN", "Lengthen", "LENGTHEN", {}}, {"ALIGN", "Align", "ALIGN", {}}, {"PEDIT", "Edit polyline", "PEDIT", {{"PEDIT", "Edit polyline", "PEDIT", {}}, {"SPLINE", "Edit spline", "SPLINEDIT", {}}}},
        {"REVERSE", "Reverse", "REVERSE", {}}, {"OVERKILL", "Remove duplicates", "OVERKILL", {}}, {"DRAWORDER", "Draw order", "DRAWORDER", {}}, {"GROUP", "Group", "GROUP", {}}, {"UNGROUP", "Ungroup", "UNGROUP", {}}, {"UNION", "Join areas", "UNION", {{"UNION", "Join areas", "UNION", {}}, {"SUBTRACT", "Cut areas out", "SUBTRACT", {}}, {"INTERSECT", "Keep the overlap", "INTERSECT", {}}}}}},
      {"Annotation", {{"MTEXT", "Text", "MTEXT", {{"MTEXT", "Multiline text", "MTEXT", {}}, {"TEXT", "Single line", "TEXT", {}}}}, {"DIM", "Dimension", "DIM", {}}},
       {{"DIMLINEAR", "Linear", "DIMLINEAR", dims}, {"MLEADER", "Leader", "MLEADER", {}}, {"TABLE", "Table", "TABLE", {}}}, true},
      {"Layers", {{"LAYER", "Layers", "LAYER", layerMore}}, {}, false, 1},
      {"Block", {{"INSERT", "Insert", "INSERT", {}}}, {{"BLOCK", "Create", "BLOCK", {}}, {"REFEDIT", "Edit", "REFEDIT", {}}, {"ATTDEF", "Attribute", "ATTDEF", {}}}, true},
      {"Properties", {{"MATCHPROP", "Match", "MATCHPROP", {}}}, {}, false, 2},
      {"Nesting", {{"NEST", "Nest", "NEST", {}}}, {}},
      {"BIM", {{"LAYER", "Layers to BIM", "LAYERSTOBIM", {}}}, {}},
      {"Utilities", {{"DIST", "Measure", "DIST", measures}}, {{"SELECTALL", "Select all", "SELECTALL", {}}, {"QSELECT", "Quick select", "QSELECT", {}}, {"FIND", "Find text", "FIND", {}}}},
      {"Clipboard", {{"PASTECLIP", "Paste", "PASTECLIP", {{"PASTECLIP", "Paste", "PASTECLIP", {}}, {"PASTECLIP", "Paste as block", "PASTEBLOCK", {}}, {"PASTECLIP", "Paste to same place", "PASTEORIG", {}}}}},
       {{"COPYCLIP", "Copy", "COPYCLIP", {}}, {"CUTCLIP", "Cut", "CUTCLIP", {}}, {"COPY", "Copy with base point", "COPYBASE", {}}}},
  };
  static const std::vector<Panel> insert{
      {"Reference", {{"XATTACH", "Attach", "XATTACH", {}}, {"IMAGE", "Picture", "IMAGEATTACH", {}}, {"PDF", "PDF", "PDFATTACH", {{"PDF", "Attach to draw over", "PDFATTACH", {}}, {"PDFOBJ", "Turn into objects", "PDFIMPORT", {}}}}}, {{"XREF", "All references", "XREF", {}}, {"XCLIP", "Clip", "XCLIP", {}}, {"PDFOBJ", "PDF to objects", "PDFIMPORT", {}}}, true},
      {"Block", {{"INSERT", "Insert", "INSERT", {}}, {"BLOCK", "Create", "BLOCK", {}}, {"REFEDIT", "Edit", "REFEDIT", {}}},
       {{"SAVE", "Save changes", "REFCLOSE Save", {}}, {"CLOSE", "Discard changes", "REFCLOSE Discard", {}}, {"COPY", "Add or take out", "REFSET", {}}, {"SAVE", "Save and go on", "BSAVE", {}}}, true},
      {"Attributes", {{"ATTDEF", "Define", "ATTDEF", {}}, {"TEXTEDIT", "Edit", "ATTEDIT", {}}}, {{"LIST", "Attributes of a block", "BATTMAN", {}}, {"REGEN", "Bring up to date", "ATTSYNC", {}}}, true},
      {"Block tools", {}, {{"LIST", "Count blocks", "BCOUNT", {}}, {"BURST", "Explode, keep text", "BURST", {}}, {"COPY", "Copy from a block", "NCOPY", {}}, {"ID", "Change base point", "CHANGEBASE", {}}}, true},
      {"Content", {{"ADCENTER", "Design Center", "ADCENTER", {}}, {"PALETTES", "Tool palettes", "TOOLPALETTES", {}}}, {}},
  };
  static const std::vector<Panel> annotate{
      {"Text", {{"MTEXT", "Multiline", "MTEXT", {}}, {"TEXT", "Single line", "TEXT", {}}}, {{"TEXTEDIT", "Edit text", "TEXTEDIT", {}}, {"STYLE", "Text styles", "STYLE", {}}, {"FIND", "Find, replace", "FIND", {}}, {"FIELD", "Field", "FIELD", {}}, {"SPELL", "Spelling", "SPELL", {}}, {"REGEN", "Update fields", "UPDATEFIELD", {}}}, true},
      {"Dimensions", {{"DIM", "Dimension", "DIM", {}}}, dims, true},
      {"Dimension tools", {{"QDIM", "Quick", "QDIM", {}}}, {{"DIMCENTER", "Centre mark", "DIMCENTER", {}}, {"DIMLINEAR", "Even spacing", "DIMSPACE", {}}, {"TEXTEDIT", "Move text", "DIMTEDIT", {}}, {"DIMSTYLE", "Annotation styles", "DIMSTYLE", {}}, {"DIM", "Smart", "SMARTDIM", {}}, {"CENTERLINE", "Centre line", "CENTERLINE", {}}, {"DIMALIGNED", "Edit dimensions", "DIMEDIT", {}}, {"DIMBREAK", "Break", "DIMBREAK", {}}, {"DIMJOGGED", "Jogged radius", "DIMJOGGED", {}}, {"OPTIONS", "Override", "DIMOVERRIDE", {}}, {"TOLERANCE", "Tolerance", "TOLERANCE", {}}}, true},
      {"Leaders", {{"MLEADER", "Leader", "MLEADER", {}}}, {{"DIMSTYLE", "Leader style", "MLEADERSTYLE", {}}}, true},
      {"Tables", {{"TABLE", "Table", "TABLE", {}}}, {}},
      {"Markup", {{"REVCLOUD", "Rev cloud", "REVCLOUD", {}}, {"WIPEOUT", "Wipeout", "WIPEOUT", {}}}, {}},
  };
  static const std::vector<Panel> parametric{
      {"Geometric", {{"AUTOCONSTRAIN", "Automatic", "AUTOCONSTRAIN", {}}, {"GCcoincident", "Coincident", "GCCOINCIDENT", {}}, {"GCparallel", "Parallel", "GCPARALLEL", {}}},
       {{"GChorizontal", "Horizontal", "GCHORIZONTAL", {}}, {"GCvertical", "Vertical", "GCVERTICAL", {}}, {"GCperpendicular", "Perpendicular", "GCPERPENDICULAR", {}}, {"GCcollinear", "In line", "GCCOLLINEAR", {}}, {"GCtangent", "Tangent", "GCTANGENT", {}}, {"GCconcentric", "Concentric", "GCCONCENTRIC", {}}, {"GCequal", "Equal", "GCEQUAL", {}}, {"GCsymmetric", "Symmetric", "GCSYMMETRIC", {}}, {"GCfix", "Fix", "GCFIX", {}}}, true},
      {"Sizes", {{"DIMLINEAR", "Linear", "DCLINEAR", {}}, {"DIMALIGNED", "Aligned", "DCALIGNED", {}}}, {{"DIMANGULAR", "Angle", "DCANGULAR", {}}, {"DIMRADIUS", "Radius", "DCRADIUS", {}}, {"DIMDIAMETER", "Diameter", "DCDIAMETER", {}}}, true},
      {"Manage", {{"PARAMETERS", "Named sizes", "PARAMETERS", {}}}, {{"ERASE", "Free objects", "DELCONSTRAINT", {}}, {"VIEW", "Show or hide signs", "CONSTRAINTBAR", {}}}, true},
  };
  static const std::vector<Panel> layout{
      {"Layout", {{"NEW", "New sheet", "LAYOUT New", {}}, {"LAYOUT", "Page setup", "PAGESETUP", {}}, {"NEW", "Sheet from template", "SHEETTEMPLATE", {}}}, {{"COPY", "Copy sheet", "LAYOUT Copy", {}}, {"TEXTEDIT", "Rename sheet", "LAYOUT Rename", {}}, {"ERASE", "Delete sheet", "LAYOUT Delete", {}}}, true},
      {"Viewports", {{"VPORTS", "Rectangle", "MVIEW", {}}}, {{"LAYOUT", "Several at once", "VIEWPORTS", {}}, {"SCALE", "Scale", "VPSCALE", {}}, {"PAN", "View through", "VPVIEW", {}}, {"XCLIP", "Any outline", "VPCLIP", {}}, {"ZOOMWIN", "Work in the model", "MSPACE", {}}, {"LAYOUT", "Back to the sheet", "PSPACE", {}}}, true},
      {"Output", {{"PLOT", "Plot", "PLOT", {}}, {"SHEETSET", "Sheet set", "SHEETSET", {}}}, {}},
  };
  static const std::vector<Panel> view{
      {"Navigate", {{"ZOOMEXT", "Extents", "ZOOM E", {}}, {"ZOOMWIN", "Window", "ZOOM W", {}}, {"ZOOMPREV", "Previous", "ZOOM P", {}}, {"PAN", "Pan", "PAN", {}}}, {{"ZOOMWIN", "Zoom to object", "ZOOM O", {}}, {"ZOOMEXT", "Zoom all", "ZOOM A", {}}, {"REGEN", "Regenerate", "REGEN", {}}}, true},
      {"Views", {{"VIEW", "Views", "VIEW", {}}}, {}},
      {"Coordinates", {{"UCS", "UCS", "UCS", {}}}, {{"UCS", "World", "UCS World", {}}, {"ALIGN", "Along an object", "UCS OBject", {}}, {"ROTATE", "Turn the view to it", "PLAN Current", {}}}, true},
      {"Windows", {{"PROPERTIES", "Properties", "PROPERTIES", {}}, {"LAYER", "Layers", "LAYER", {}}}, {{"LIST", "Command history", "TEXTSCR", {}}, {"CLEAN", "Clean screen", "CLEANSCREENON", {}}, {"OPTIONS", "Settings", "OPTIONS", {}}}, true},
      {"Show", {}, {{"LAYOFF", "Hide objects", "HIDEOBJECTS", {}}, {"LAYISO", "Isolate objects", "ISOLATEOBJECTS", {}}, {"LAYON", "Show all", "UNISOLATEOBJECTS", {}}}, true},
  };
  static const std::vector<Panel> manage{
      {"Clean up", {{"PURGE", "Purge", "PURGE All", {}}, {"OVERKILL", "Overkill", "OVERKILL", {}}, {"AUDIT", "Audit", "AUDIT Yes", {}}}, {{"OPEN", "Recover a drawing", "RECOVER", {}}, {"AREA", "Limits", "LIMITS", {}}, {"LAYER", "Layer states", "LAYERSTATE", {}}}, true},
      {"Styles", {{"STYLE", "Text", "STYLE", {}}, {"DIMSTYLE", "Dimension", "DIMSTYLE", {}}, {"LINETYPE", "Line types", "LINETYPE", {}}}, {{"POINT", "Point style", "PTYPE", {}}, {"UNITS", "Units", "UNITS", {}}, {"TEXTEDIT", "Rename", "RENAME", {}}}, true},
      {"Settings", {{"OSNAP", "Drafting", "DSETTINGS", {}}, {"OPTIONS", "Settings", "OPTIONS", {}}}, {}},
      {"Routines", {{"APPLOAD", "Load", "APPLOAD", {}}, {"OPEN", "Run script", "SCRIPT", {}}}, {}},
      {"Help", {{"HELP", "Commands", "HELP", {}}}, {}},
  };
  static const std::vector<Panel> output{
      {"Plot", {{"PLOT", "Plot", "PLOT", {}}, {"LAYOUT", "Page setup", "PAGESETUP", {}}, {"SHEETSET", "Sheet set", "SHEETSET", {}}}, {}},
      {"Files", {{"SAVEAS", "Save as", "SAVEAS", {}}}, {}},
  };
  static const std::vector<Panel> express{
      {"Text", {{"ARCTEXT", "Arc text", "ARCTEXT", {}}}, {{"TEXTFIT", "Fit text", "TEXTFIT", {}}, {"TEXTMASK", "Mask behind text", "TEXTMASK", {}}, {"WIPEOUT", "Remove mask", "TEXTUNMASK", {}}, {"TXTEXP", "Text to lines", "TXTEXP", {}}}, true},
      {"Modify", {{"EXTRIM", "Extrim", "EXTRIM", {}}, {"CLOSELINE", "Close line", "CLOSELINE", {}}}, {{"MOCORO", "Move, copy, turn", "MOCORO", {}}, {"STRETCH", "Multiple stretch", "MSTRETCH", {}}, {"XPLODE", "Explode with options", "XPLODE", {}}}, true},
      {"Draw", {{"SUPERHATCH", "Super hatch", "SUPERHATCH", {}}}, {}},
      {"Measure", {{"RAPIDDIST", "Quick measure", "RAPIDDIST", {}}, {"AREATABLE", "Area table", "AREATABLE", {}}}, {{"LIST", "Lists of objects", "DATAEXTRACTION", {}}}, true},
      {"Layers", {{"AUTOLAYER", "Auto layer", "AUTOLAYER", {}}}, {}},
      {"Steps", {{"RECORD", "Record", "ACTRECORD", {}}, {"STOP", "Stop", "ACTSTOP", {}}}, {{"OPEN", "Play", "SCRIPT", {}}, {"APPLOAD", "Load routines", "APPLOAD", {}}, {"COMPARE", "Compare", "COMPARE", {}}}, true},
      {"Settings", {}, {{"TEXTEDIT", "Short forms", "ALIASEDIT", {}}, {"OPTIONS", "Settings by name", "SYSVDLG", {}}}, true},
  };
  static const std::vector<Panel>* all[] = {&home, &insert, &annotate, &parametric, &layout, &view, &manage, &output, &express};
  return *all[tab];
}

// Colour, line type and weight of what is picked, or of what is drawn next.
void DraftUi::propertyBoxes(ImVec2 at) {
  const float wide = (named_ ? 112 : 182) * ui_;
  if (named_) {
    int i = 0;
    for (const char* n : {"Colour", "Line type", "Weight"}) nameBeside(ImGui::GetWindowDrawList(), n, {at.x + 6 * ui_, at.y + (15 + 26 * float(i++)) * ui_}, at.x + 70 * ui_, kDim);
  }
  Tables t = d().db.tables();
  Props q = t.current;
  const Entity* one = nullptr;
  bool same[3] = {true, true, true};
  if (!ses().busy()) for (Id i : ses().selection) if (auto* e = d().db.get(i)) {
    if (!one) one = e, q = e->props;
    same[0] &= e->props.color == q.color && e->props.trueColor == q.trueColor;
    same[1] &= e->props.linetype == q.linetype;
    same[2] &= e->props.lineweight == q.lineweight;
  }
  Props was = q;
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {4 * ui_, 2 * ui_});
  ImGui::SetCursorScreenPos({at.x + (named_ ? 70 : 2) * ui_, at.y + 3 * ui_});
  bool c = colorCombo("##rc", q, wide, true);
  ImGui::SetCursorScreenPos({at.x + (named_ ? 70 : 2) * ui_, at.y + 29 * ui_});
  c |= linetypeCombo("##rl", q.linetype, wide, true);
  ImGui::SetCursorScreenPos({at.x + (named_ ? 70 : 2) * ui_, at.y + 55 * ui_});
  c |= lineweightCombo("##rw", q.lineweight, wide, true);
  ImGui::PopStyleVar();
  if (c) {
    if (one) edit("Properties", [&] {
      for (Id i : ses().selection) if (auto* e = d().db.get(i)) {
        Entity k = *e;
        if (q.color != was.color || q.trueColor != was.trueColor) k.props.color = q.color, k.props.trueColor = q.trueColor;
        if (q.linetype != was.linetype) k.props.linetype = q.linetype;
        if (q.lineweight != was.lineweight) k.props.lineweight = q.lineweight;
        d().db.set(i, k);
      }
    });
    else changeTables("Current properties", [&](Tables& k) { q.layer = k.current.layer; k.current = q; });
  }
}

// The current layer, and what is done to the layer of a picked object.
void DraftUi::layerTools(ImVec2 at) {
  ImGui::SetCursorScreenPos({at.x + 4 * ui_, at.y + 3 * ui_});
  layerCombo(214 * ui_);
  static const Button tools[] = {{"LAYOFF", "Turn off", "LAYOFF", {}}, {"LAYISO", "Isolate", "LAYISO", {}}, {"LAYFRZ", "Freeze", "LAYFRZ", {}}, {"LAYLCK", "Lock", "LAYLCK", {}}, {"LAYMCUR", "Make current", "LAYMCUR", {}}, {"LAYMCH", "Match layer", "LAYMCH", {}}};
  for (int i = 0; i < 6; ++i) {
    ImGui::SetCursorScreenPos({at.x + 2 * ui_ + float(i % 2) * 117 * ui_, at.y + 28 * ui_ + float(i / 2) * 18.5f * ui_});
    namedButton(tools[i], {(i % 2 ? 106 : 116) * ui_, 18 * ui_}, false, 16 * ui_);
  }
}

float DraftUi::panel(const Panel& p, float h, bool measure) {
  const float big = 52 * ui_, cell = 24 * ui_, gap = 2 * ui_, body = h - 18 * ui_;
  auto wide = [&](const Button& b) { return std::max(big, ImGui::CalcTextSize(b.label).x + 8 * ui_); };
  float W = 0;
  for (auto& b : p.big) W += wide(b) + gap;
  if (p.kind == 1) W += 212 * ui_;             // layers
  else if (p.kind == 2) W += 190 * ui_;        // properties
  std::vector<float> colW;
  for (std::size_t i = 0; i < p.rows.size(); i += 3) {
    float w = cell;
    for (std::size_t k = i; k < std::min(i + 3, p.rows.size()); ++k) {
      float q = cell + (p.rows[k].more.empty() ? 0 : 11 * ui_);
      if (p.labels) q += ImGui::CalcTextSize(p.rows[k].label).x + 8 * ui_;
      w = std::max(w, q);
    }
    colW.push_back(w);
    W += w + gap;
  }
  W = std::max(W, ImGui::CalcTextSize(p.title).x) + 8 * ui_;
  if (measure) return W;
  ImVec2 o = ImGui::GetCursorScreenPos();
  float x = o.x + 4 * ui_;
  for (auto& b : p.big) {
    ImGui::SetCursorScreenPos({x, o.y + 2 * ui_});
    toolButton(b, {wide(b), body - 4 * ui_}, 1);
    x += wide(b) + gap;
  }
  if (p.kind == 1) {
    ImGui::SetCursorScreenPos({x + 2 * ui_, o.y + 4 * ui_});
    layerCombo(206 * ui_);
    static const Button tools[] = {{"LAYOFF", "Turn off the layer of a picked object", "LAYOFF", {}}, {"LAYISO", "Show only the picked object's layer", "LAYISO", {}}, {"LAYFRZ", "Freeze the layer of a picked object", "LAYFRZ", {}},
        {"LAYLCK", "Lock the layer of a picked object", "LAYLCK", {}}, {"LAYMCUR", "Make the picked object's layer current", "LAYMCUR", {}}, {"LAYMCH", "Move objects to the layer of another", "LAYMCH", {}},
        {"LAYON", "Turn all layers on", "LAYON", {}}, {"LAYISO", "Undo Isolate", "LAYUNISO", {}}, {"LAYTHW", "Thaw all layers", "LAYTHW", {}}, {"LAYULK", "Unlock the layer of a picked object", "LAYULK", {}},
        {"MOVE", "Move objects to the current layer", "LAYCUR", {}}, {"COPY", "Copy objects to another layer", "COPYTOLAYER", {}}};
    for (int i = 0; i < 12; ++i) {
      ImGui::SetCursorScreenPos({x + 2 * ui_ + float(i % 6) * (cell + 12 * ui_), o.y + 34 * ui_ + float(i / 6) * (cell + 1 * ui_)});
      toolButton(tools[i], {cell, cell - 1 * ui_}, 0);
    }
  } else if (p.kind == 2) {
    propertyBoxes({x, o.y});
  }
  std::size_t col = 0;
  for (std::size_t i = 0; i < p.rows.size(); i += 3, ++col) {
    for (std::size_t k = i; k < std::min(i + 3, p.rows.size()); ++k) {
      ImGui::SetCursorScreenPos({x, o.y + 3 * ui_ + float(k - i) * (body - 4 * ui_) / 3});
      toolButton(p.rows[k], {colW[col], cell}, p.labels ? 2 : 0);
    }
    x += colW[col] + gap;
  }
  auto* dl = ImGui::GetWindowDrawList();
  ImVec2 ts = ImGui::CalcTextSize(p.title);
  dl->AddText({o.x + (W - ts.x) / 2, o.y + body}, kDim, p.title);
  dl->AddLine({o.x + W, o.y + 4 * ui_}, {o.x + W, o.y + h - 4 * ui_}, kLine);
  return W;
}

// The panels of the picked tab with a name on every tool. What there is no room for goes under "3 more", and at
// last a whole panel into one button.
void DraftUi::namedPanels(ImVec2 pos, ImVec2 size) {
  const float u = ui_, row = 26 * u, big = 32 * u, small = 20 * u, tileH = 80 * u;
  auto* dl = ImGui::GetWindowDrawList();
  struct Fit { const Panel* p; std::vector<float> bigW, colW; int cols = 0; bool folded = false; };
  std::vector<Fit> all;
  for (auto& p : panels(ribbonTab_)) {
    if (ribbonTab_ == 0 && prefs_.drawTools && std::string(p.title) == "Draw") continue;   // they stand on the left
    Fit f{&p, {}, {}, 0, false};
    for (auto& b : p.big) f.bigW.push_back(std::max(62 * u, nameNeeds(b.label) + 8 * u));
    for (std::size_t i = 0; i < p.rows.size(); i += 3) {
      float w = 0;
      for (std::size_t k = i; k < std::min(i + 3, p.rows.size()); ++k) w = std::max(w, nameWidth(p.rows[k].label) + small + (p.rows[k].more.empty() ? 16 : 28) * u);
      f.colW.push_back(w);
    }
    all.push_back(std::move(f));
  }
  const float own[3] = {0, 226 * u, 184 * u};
  auto width = [&](const Fit& f) {
    if (f.folded) return std::max(66 * u, nameNeeds(f.p->title) + 12 * u);
    float w = 8 * u + own[f.p->kind];
    for (float b : f.bigW) w += b;
    for (int i = 0; i < f.cols; ++i) w += f.colW[std::size_t(i)];
    if (f.cols < int(f.colW.size())) w += 54 * u;
    return std::max(w, nameWidth(f.p->title) + 14 * u);
  };
  auto total = [&] { float w = 0; for (auto& f : all) w += width(f); return w; };
  const float room = size.x - 4 * u;
  for (auto& f : all) f.folded = true;
  // The layers and the properties are wanted most, then the others from the left.
  for (int pass : {0, 1, 2})
    for (auto& f : all) {
      const int turn = f.p->kind == 1 ? 1 : f.p->kind == 2 ? 2 : &f - all.data() < 1 ? 0 : 2;
      if (turn != pass) continue;
      f.folded = false, f.cols = f.p->big.empty() ? 1 : 0;
      if (total() > room) f.folded = true, f.cols = 0;
      else if (turn == 0)                                  // the first ones, which change what is drawn, show whole
        while (f.cols < int(f.colW.size()))
          if (++f.cols; total() > room) { --f.cols; break; }
    }
  for (bool grown = true; grown;) {
    grown = false;
    for (auto& f : all)
      if (!f.folded && f.cols < int(f.colW.size())) {
        if (++f.cols; total() > room) --f.cols;
        else grown = true;
      }
  }
  float x = pos.x + 2 * u;
  const float titleY = pos.y + size.y - nameSize() - 3 * u;
  for (auto& f : all) {
    const Panel& p = *f.p;
    const float w = width(f);
    ImGui::PushID(p.title);
    ImVec2 at{x + 4 * u, pos.y + 3 * u};
    std::vector<Button> rest;
    bool open = false;
    if (f.folded) {
      ImGui::SetCursorScreenPos(at);
      const ImVec2 box{w - 8 * u, size.y - 8 * u};
      open = ImGui::InvisibleButton("panel", box);
      mapped("button", std::string("panel\t") + p.title, at, box);
      if (ImGui::IsItemHovered() || ImGui::IsPopupOpen("rest")) dl->AddRectFilled(at, {at.x + box.x, at.y + box.y}, kHover, 4 * u);
      drawIcon(dl, p.big.empty() ? p.rows[0].icon : p.big[0].icon, {at.x + (box.x - big) / 2, at.y + 4 * u}, big, kInk, kAccent);
      nameBelow(dl, p.title, {at.x + box.x / 2, at.y + big + 6 * u}, box.x, kInk);
      const ImVec2 c{at.x + box.x / 2, at.y + big + 6 * u + 2.1f * nameSize()};
      dl->AddTriangleFilled({c.x - 4 * u, c.y - 2 * u}, {c.x + 4 * u, c.y - 2 * u}, {c.x, c.y + 3 * u}, kDim);
      rest = p.big;
      rest.insert(rest.end(), p.rows.begin(), p.rows.end());
    } else {
      for (std::size_t i = 0; i < p.big.size(); ++i) {
        ImGui::SetCursorScreenPos(at);
        namedButton(p.big[i], {f.bigW[i], tileH}, true, big);
        at.x += f.bigW[i];
      }
      if (p.kind == 1) {
        layerTools(at);
        at.x += own[1];
      } else if (p.kind == 2) {
        propertyBoxes(at);
        at.x += own[2];
      }
      for (int c = 0; c < f.cols; ++c) {
        for (int r = 0; r < 3 && std::size_t(c * 3 + r) < p.rows.size(); ++r) {
          ImGui::SetCursorScreenPos({at.x, at.y + float(r) * row});
          namedButton(p.rows[std::size_t(c * 3 + r)], {f.colW[std::size_t(c)] - 2 * u, row}, false, small);
        }
        at.x += f.colW[std::size_t(c)];
      }
      if (std::size_t(f.cols) * 3 < p.rows.size()) {
        rest.assign(p.rows.begin() + f.cols * 3, p.rows.end());
        ImGui::SetCursorScreenPos(at);
        const ImVec2 box{50 * u, tileH};
        open = ImGui::InvisibleButton("more", box);
        mapped("button", std::string("more\t") + p.title, at, box);
        if (ImGui::IsItemHovered() || ImGui::IsPopupOpen("rest")) dl->AddRectFilled(at, {at.x + box.x, at.y + box.y}, kHover, 4 * u);
        const ImVec2 m{at.x + box.x / 2, at.y + 4 * u + big / 2};
        for (int k = -1; k <= 1; ++k) dl->AddCircleFilled({m.x + float(k) * 7 * u, m.y}, 2 * u, kInk);
        nameBelow(dl, std::to_string(rest.size()) + " more", {m.x, at.y + big + 6 * u}, box.x, kInk);
      }
      nameLine(dl, p.title, x + w / 2, titleY, w - 4 * u, kDim);
    }
    if (open) ImGui::OpenPopup("rest");
    const bool right = x + w / 2 > pos.x + size.x * 0.6f;
    ImGui::SetNextWindowPos({right ? x + w : f.folded ? x : at.x, pos.y + size.y + u}, 0, {right ? 1.f : 0.f, 0});
    if (p.kind == 0) namedList("rest", rest, p.title);
    else if (ImGui::BeginPopup("rest", ImGuiWindowFlags_NoMove)) {        // folded: its boxes too
      const ImVec2 q = ImGui::GetCursorScreenPos();
      if (p.kind == 1) layerTools(q);
      else propertyBoxes(q);
      ImGui::SetCursorScreenPos(q);
      ImGui::Dummy({own[p.kind], 82 * u});
      for (std::size_t i = 0; i < p.big.size(); ++i) namedButton(p.big[i], {200 * u, 28 * u}, false, small);
      ImGui::EndPopup();
    }
    ImGui::PopID();
    x += w;
    dl->AddLine({x, pos.y + 6 * u}, {x, pos.y + size.y - 7 * u}, kLine);
  }
}

// What draws, down the left side; its right edge can be dragged as on the 3D screen.
void DraftUi::drawColumn(ImVec2 pos, ImVec2 size) {
  FixedWindow w("##draw", pos, size, kPanel);
  const float u = ui_, end = pos.y + size.y;
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddLine({pos.x + size.x - 1, pos.y}, {pos.x + size.x - 1, end}, kLine);
  std::vector<Button> all = panels(0)[0].big;
  all.insert(all.end(), panels(0)[0].rows.begin(), panels(0)[0].rows.end());
  const bool names = prefs_.drawWidth >= kSideNames;
  for (auto& b : all) if (names && prefs_.drawWidth < 150 && std::string(b.cmd) == "XLINE") b.label = "Constr. line";
  const int n = prefs_.drawWidth >= 60 ? 2 : 1;
  const float edge = 6 * u, wide = std::floor((size.x - edge - 2 * u) / float(n));
  const float icon = names ? std::min(40 * u, 24 * u + std::max(0.f, wide - 56 * u) * 0.4f) : std::min(wide - 6 * u, 24 * u);
  float y = pos.y + 4 * u;
  if (names) nameLine(dl, "Draw", pos.x + size.x / 2, y, size.x, kDim), y += nameSize() + 5 * u;
  std::size_t i = 0;
  std::vector<Button> rest;
  while (i < all.size()) {
    const std::size_t to = std::min(all.size(), i + std::size_t(n));
    bool two = false;
    for (std::size_t k = i; k < to; ++k) two = two || !nameLines(all[k].label, wide - 4).second.empty();
    const float h = names ? icon + 9 * u + nameSize() * (two ? 1.88f : 1.f) : icon + 7 * u;
    // The last row that fits keeps a place for the others.
    const bool last = y + h + (names ? icon + 9 * u + nameSize() * 1.88f : h) > end - 2 * u && to < all.size();
    for (std::size_t k = i; k < to; ++k) {
      const ImVec2 at{pos.x + 2 * u + float(k - i) * wide, y};
      ImGui::SetCursorScreenPos(at);
      if (last && k + 1 == to) {
        rest.assign(all.begin() + std::ptrdiff_t(k), all.end());
        if (ImGui::InvisibleButton("more", {wide, h})) ImGui::OpenPopup("rest");
        mapped("button", "more\tDraw", at, {wide, h});
        if (ImGui::IsItemHovered()) dl->AddRectFilled(at, {at.x + wide, at.y + h}, kHover, 4 * u);
        const ImVec2 m{at.x + wide / 2, names ? at.y + 4 * u + icon / 2 : at.y + h / 2};
        for (int q = -1; q <= 1; ++q) dl->AddCircleFilled({m.x + float(q) * 6 * u, m.y}, 1.8f * u, kInk);
        if (names) nameBelow(dl, std::to_string(rest.size()) + " more", {m.x, at.y + icon + 6 * u}, wide, kInk);
      } else if (names) namedButton(all[k], {wide, h}, true, icon);
      else namedButton({all[k].icon, all[k].label, all[k].cmd, all[k].more}, {wide, h}, true, icon, true);
    }
    y += h;
    i = to;
    if (last) break;
  }
  ImGui::SetNextWindowPos({pos.x + size.x + 2 * u, end - 4 * u}, 0, {0, 1});
  namedList("rest", rest, nullptr);
  ImGui::SetCursorScreenPos({pos.x + size.x - edge, pos.y});
  ImGui::InvisibleButton("##draw width", {edge, size.y});
  const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  if (hot || held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  if (hot && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Drag to make this wider or narrower.\nDouble-click for the usual width.");
  if (held) {
    const float q = std::clamp((ImGui::GetIO().MousePos.x - pos.x) / u, 40.f, 260.f);
    prefs_.drawWidth = q < 58 ? 42 : q < (kSideNames + kSideIcons) / 2 ? kSideIcons : std::max(q, kSideNames);
  }
  if (hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) prefs_.drawWidth = kSideUsual;
  if (ImGui::IsItemDeactivated()) savePrefs();
  for (int k = -1; k <= 1; ++k) dl->AddCircleFilled({pos.x + size.x - 3.5f * u, pos.y + size.y / 2 + float(k) * 8 * u}, 1.3f * u, hot || held ? kAccent : kDim);
}

void DraftUi::ribbon(ImVec2 pos, ImVec2 size) {
  FixedWindow w("##ribbon", pos, size, kPanel);
  auto* dl = ImGui::GetWindowDrawList();
  const float th = 24 * ui_;
  dl->AddRectFilled(pos, {pos.x + size.x, pos.y + th}, kBar);
  ImVec2 mark{0, 0};                                         // the line over the picked tab, which glides to it
  static const char* tabs[] = {"Home", "Insert", "Annotate", "Parametric", "Layout", "View", "Manage", "Output", "Express"};
  float x = pos.x + 6 * ui_;
  for (int i = 0; i < int(std::size(tabs)); ++i) {
    float bw = ImGui::CalcTextSize(tabs[i]).x + 22 * ui_;
    ImGui::SetCursorScreenPos({x, pos.y});
    ImGui::PushID(i);
    ImGui::InvisibleButton("t", {bw, th});
    if (ImGui::IsItemClicked()) { if (ribbonTab_ == i && prefs_.ribbon && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) prefs_.ribbon = false; else ribbonTab_ = i, prefs_.ribbon = true; }
    bool on = ribbonTab_ == i && prefs_.ribbon;
    if (on || ImGui::IsItemHovered()) dl->AddRectFilled({x, pos.y + 2 * ui_}, {x + bw, pos.y + th}, on ? kPanel : kHover, 4 * ui_, ImDrawFlags_RoundCornersTop);
    if (on) mark = {x, x + bw};
    dl->AddText({x + 11 * ui_, pos.y + (th - ImGui::GetFontSize()) / 2}, on ? kInk : kDim, tabs[i]);
    ImGui::PopID();
    x += bw + 2 * ui_;
  }
  if (!prefs_.ribbon) return;

  const float h = size.y - th;
  if (mark.y > mark.x) {
    const float a = motion::ease(ImGui::GetID("mark from"), mark.x, 0.16f), z = motion::ease(ImGui::GetID("mark to"), mark.y, 0.16f);
    dl->AddRectFilled({a + 4 * ui_, pos.y + 2 * ui_}, {z - 4 * ui_, pos.y + 4 * ui_}, kAccent);
  }
  int way = 1;
  const float in = motion::since(ImGui::GetID("ribbon tab"), ribbonTab_, 0.2f, &way);
  const motion::Shift shift(dl);
  if (named_) return namedPanels({pos.x, pos.y + th}, {size.x, h}), shift.end({float(way) * (1 - in) * 46 * ui_, 0}, in);
  auto& ps = panels(ribbonTab_);
  // Panels that do not fit fold into a button, the last ones first.
  float total = 0;
  std::vector<float> ws;
  for (auto& p : ps) ws.push_back(panel(p, h, true)), total += ws.back();
  std::vector<bool> fold(ps.size(), false);
  static const int order[] = {8, 2, 7, 6, 5, 3, 4, 1, 0};
  auto folded = [&](const char* title) { return std::max(50 * ui_, ImGui::CalcTextSize(title).x + 10 * ui_); };
  for (int k : order) if (total > size.x && k < int(ps.size())) if (float f = folded(ps[std::size_t(k)].title); ws[std::size_t(k)] > f) total -= ws[std::size_t(k)] - f, fold[std::size_t(k)] = true;
  x = pos.x + 2 * ui_;
  for (std::size_t i = 0; i < ps.size(); ++i) {
    ImGui::SetCursorScreenPos({x, pos.y + th});
    ImGui::PushID(int(i) + 100 * ribbonTab_);
    if (fold[i]) {
      const float fw = folded(ps[i].title);
      const char* ic = !ps[i].big.empty() ? ps[i].big[0].icon : ps[i].rows[0].icon;
      ImGui::SetCursorScreenPos({x + 3 * ui_, pos.y + th + 4 * ui_});
      if (iconButton("fold", ic, "", {fw - 6 * ui_, h - 24 * ui_}, false, ps[i].title, 1)) ImGui::OpenPopup("panel");
      ImVec2 ts = ImGui::CalcTextSize(ps[i].title);
      dl->AddText({x + (fw - ts.x) / 2, pos.y + size.y - 18 * ui_}, kDim, ps[i].title);
      ImVec2 dm{x + fw / 2, pos.y + th + 46 * ui_};
      dl->AddTriangleFilled({dm.x - 4 * ui_, dm.y - 2 * ui_}, {dm.x + 4 * ui_, dm.y - 2 * ui_}, {dm.x, dm.y + 3 * ui_}, kDim);
      dl->AddLine({x + fw, pos.y + th + 4 * ui_}, {x + fw, pos.y + size.y - 4 * ui_}, kLine);
      if (ImGui::BeginPopup("panel")) {
        ImGui::Dummy({ws[i], 1});
        ImGui::SetCursorScreenPos({ImGui::GetWindowPos().x + 6 * ui_, ImGui::GetWindowPos().y + 6 * ui_});
        panel(ps[i], h, false);
        ImGui::SetCursorScreenPos({ImGui::GetWindowPos().x + 6 * ui_, ImGui::GetWindowPos().y + h});
        ImGui::Dummy({1, 1});
        ImGui::EndPopup();
      }
      x += fw;
    } else x += panel(ps[i], h, false);
    ImGui::PopID();
  }
}

// ---- tabs -------------------------------------------------------------------------------------------------------

void DraftUi::fileTabs(ImVec2 p, ImVec2 size) {
  FixedWindow w("##files", p, size, kLine);
  auto* dl = ImGui::GetWindowDrawList();
  float x = p.x + 2 * ui_;
  int close = -1;
  for (int i = 0; i < int(docs_.size()); ++i) {
    auto& k = *docs_[std::size_t(i)];
    std::string t = k.name + (dirty(k) ? "*" : "");
    float bw = ImGui::CalcTextSize(t.c_str()).x + 40 * ui_;
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos({x, p.y});
    if (ImGui::InvisibleButton("f", {bw - 20 * ui_, size.y})) { cur_ = i; hot_.clear(); }
    bool over = ImGui::IsItemHovered();
    if (over && !k.path.empty()) ImGui::SetItemTooltip("%s", k.path.c_str());
    if (i == cur_ || over) dl->AddRectFilled({x, p.y + 2 * ui_}, {x + bw, p.y + size.y}, i == cur_ ? kPanel : kHover, 3 * ui_, ImDrawFlags_RoundCornersTop);
    dl->AddText({x + 9 * ui_, p.y + (size.y - ImGui::GetFontSize()) / 2}, i == cur_ ? kInk : kDim, t.c_str());
    ImGui::SetCursorScreenPos({x + bw - 20 * ui_, p.y + 4 * ui_});
    if (iconButton("x", "CLOSE", "", {16 * ui_, 16 * ui_}, false, "Close", 0)) close = i;
    ImGui::PopID();
    x += bw + 2 * ui_;
  }
  ImGui::SetCursorScreenPos({x + 2 * ui_, p.y + 2 * ui_});
  if (iconButton("+", "ID", "", {20 * ui_, 20 * ui_}, false, "New drawing", 0)) newDrawing();
  if (close >= 0) host_.close(docs_[std::size_t(close)]->key);
}

void DraftUi::spaceTabs(ImVec2 p, ImVec2 size) {
  FixedWindow w("##spaces", p, size, kLine);
  auto* dl = ImGui::GetWindowDrawList();
  std::vector<std::string> names{""};
  for (auto& l : d().db.tables().layouts) names.push_back(l.name);
  float x = p.x + 4 * ui_;
  for (auto& n : names) {
    const char* t = n.empty() ? "Model" : n.c_str();
    float bw = ImGui::CalcTextSize(t).x + 22 * ui_;
    ImGui::PushID(t);
    ImGui::SetCursorScreenPos({x, p.y});
    bool on = d().shown() == n;
    if (ImGui::InvisibleButton("s", {bw, size.y}) && !on) { if (ses().busy()) ses().escape(); request({"space", n, {}}); }
    if (ImGui::BeginPopupContextItem("menu")) {
      if (ImGui::MenuItem("New layout")) run("LAYOUT New ;");
      if (!n.empty()) {
        request({"space", n, {}});
        if (ImGui::MenuItem("Rename...")) run("LAYOUT Rename");
        if (ImGui::MenuItem("Copy")) run("LAYOUT Copy");
        if (ImGui::MenuItem("Delete")) run("LAYOUT Delete");
        ImGui::Separator();
        if (ImGui::MenuItem("Page setup...")) pagesetup_ = true;
        if (ImGui::MenuItem("Sheet from template...")) templates_.open = templates_.front = true;
        if (ImGui::MenuItem("Plot...")) plot_ = true;
      }
      ImGui::EndPopup();
    }
    if (on || ImGui::IsItemHovered()) dl->AddRectFilled({x, p.y}, {x + bw, p.y + size.y - 2 * ui_}, on ? kPanel : kHover, 3 * ui_, ImDrawFlags_RoundCornersBottom);
    dl->AddText({x + 11 * ui_, p.y + (size.y - ImGui::GetFontSize()) / 2}, on ? kInk : kDim, t);
    ImGui::PopID();
    x += bw + 2 * ui_;
  }
  ImGui::SetCursorScreenPos({x + 2 * ui_, p.y + 2 * ui_});
  if (iconButton("+", "ID", "", {20 * ui_, 20 * ui_}, false, "New layout", 0)) run("LAYOUT New ;");
}

// ---- command line -----------------------------------------------------------------------------------------------

void DraftUi::typed(const std::string& s) {
  typed_ += s;
  suggestAt_ = -1;
  historyAt_ = -1;
}

void DraftUi::submit(bool) {
  auto& s = ses();
  std::string t = typed_;
  if (!s.busy() && suggestAt_ >= 0) {
    auto k = Commands::instance().complete(t, 60);
    if (suggestAt_ < int(k.size())) t = k[std::size_t(suggestAt_)]->name;
  }
  typed_.clear();
  suggestAt_ = historyAt_ = -1;
  if (!t.empty() && (history_.empty() || history_.back() != t)) history_.push_back(t);
  if (s.busy()) print(s.prompt() + " " + t);
  else {
    std::string name = t.empty() ? s.last() : t;
    if (!name.empty()) {
      auto* c = Commands::instance().find(name);
      print("Command: " + (t.empty() ? name : c && lower(c->name) != lower(t) ? t + "  " + c->name : t));
      if (c) {
        std::erase(recent_, c->name);
        recent_.insert(recent_.begin(), c->name);
        if (recent_.size() > 10) recent_.pop_back();
      }
    }
  }
  if (s.busy() && !s.wantsText() && t.size() > 1 && t[0] == '\'') {    // 'ZOOM: inside the running command
    if (!startAside(t.substr(1))) print("That command cannot run inside another one.");
    return;
  }
  s.cursor = cursor_;
  // A distance typed while following a tracking line that starts elsewhere is measured from there.
  if (s.busy() && !t.empty() && (s.ask()->want & WantPoint) && !(s.ask()->want & (WantNumber | WantAngle)) && !guides_.empty() && !guides_[0].fromBase && !snap_.kind)
    if (auto v = parseLength(t)) {
      P2 o = guides_[0].o;
      s.point(o + (cursor_ - o).unit() * *v);
      requests();
      return;
    }
  s.relativeInput = prefs_.dyn && s.busy() && s.ask() && (s.ask()->want & WantPoint) && !s.ask()->selecting;
  s.text(t);
  requests();
}

const std::vector<Shortcut>& DraftUi::usualKeys() {
  static const std::vector<Shortcut> k = {
      {"F1", "HELP", "Commands and keys"}, {"F2", "TEXTSCR", "Command history"}, {"F3", "OSNAP on or off", ""}, {"F7", "Grid on or off", ""}, {"F8", "Ortho on or off", ""},
      {"F9", "Snap to spacing on or off", ""}, {"F10", "Polar tracking on or off", ""}, {"F11", "Object snap tracking on or off", ""}, {"F12", "Dynamic input on or off", ""},
      {"Ctrl+N", "NEW", "New drawing"}, {"Ctrl+O", "OPEN", "Open"}, {"Ctrl+S", "QSAVE", "Save"}, {"Ctrl+Shift+S", "SAVEAS", "Save under another name"}, {"Ctrl+P", "PLOT", "Print"},
      {"Ctrl+Q", "QUIT", "Close " AK_APP_NAME}, {"Ctrl+Z", "U", "Undo"}, {"Ctrl+Y", "REDO", "Redo"}, {"Ctrl+A", "SELECTALL", "Pick everything"}, {"Ctrl+C", "COPYCLIP", "Copy"},
      {"Ctrl+Shift+C", "COPYBASE", "Copy with a base point"}, {"Ctrl+X", "CUTCLIP", "Cut"}, {"Ctrl+V", "PASTECLIP", "Paste"}, {"Ctrl+Shift+V", "PASTEBLOCK", "Paste as a block"},
      {"Ctrl+0", "CLEANSCREENON", "Clean screen"}, {"Ctrl+1", "PROPERTIES", "Properties"}, {"Ctrl+Tab", "Next drawing", ""}, {"Delete", "ERASE", "Erase what is picked"},
  };
  return k;
}

void DraftUi::keys() {
  ImGuiIO& io = ImGui::GetIO();
  const bool ctrl = io.KeyCtrl, shift = io.KeyShift;
  for (auto& [chord, command] : keys_)                      // function keys work while a box has the letters
    if (const Chord c = parseChord(chord); c.key >= ImGuiKey_F1 && c.key <= ImGuiKey_F12 && c.pressed()) {
      if (!command.empty()) run(command);
      return;
    }
  auto hit = [](ImGuiKey k, bool rep = false) { return ImGui::IsKeyPressed(k, rep); };
  escapeTaken = false;
  if (hit(ImGuiKey_Escape)) {
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) escapeTaken = true, ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->OpenPopupStack.Size - 1, true);
    else if (!io.WantTextInput && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
      if (!typed_.empty() && !ses().busy()) typed_.clear();
      else if (windowing_) windowing_ = false;
      else { typed_.clear(); ses().escape(); hot_.clear(); requests(); }
      suggestAt_ = historyAt_ = -1;
    }
  }
  if (hit(ImGuiKey_F1)) help_ = !help_;
  if (hit(ImGuiKey_F2)) textscr_ = !textscr_;
  auto flip = [&](bool& b, const char* n) { b = !b; print(std::string("<") + n + (b ? " on>" : " off>")); };
  if (hit(ImGuiKey_F3)) flip(prefs_.osnap, "Osnap");
  if (hit(ImGuiKey_F7)) flip(prefs_.grid, "Grid");
  if (hit(ImGuiKey_F8)) { flip(prefs_.ortho, "Ortho"); if (prefs_.ortho) prefs_.polar = false; }
  if (hit(ImGuiKey_F9)) flip(prefs_.snap, "Snap");
  if (hit(ImGuiKey_F10)) { flip(prefs_.polar, "Polar"); if (prefs_.polar) prefs_.ortho = false; }
  if (hit(ImGuiKey_F11)) flip(prefs_.otrack, "Otrack");
  if (hit(ImGuiKey_F12)) flip(prefs_.dyn, "Dynamic input");
  if (io.WantTextInput) return;
  for (auto& [chord, command] : keys_)                      // the user's own come first
    if (const Chord c = parseChord(chord); c.pressed()) {
      if (!command.empty()) run(command);
      return;
    }
  const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  if (ctrl && !io.KeyAlt) {
    if (hit(ImGuiKey_N)) run("NEW");
    if (hit(ImGuiKey_O)) run("OPEN");
    if (hit(ImGuiKey_S)) run(shift ? "SAVEAS" : "QSAVE");
    if (hit(ImGuiKey_P)) run("PLOT");
    if (hit(ImGuiKey_Q)) run("QUIT");
    if (hit(ImGuiKey_Z, true)) doUndo(false);
    if (hit(ImGuiKey_Y, true)) doUndo(true);
    if (hit(ImGuiKey_A)) {
      if (!ses().busy()) run("SELECTALL");
      else if (ses().ask() && (ses().ask()->want & draft::WantWindow)) ses().text("ALL"), requests();   // answers "Select objects"
    }
    if (hit(ImGuiKey_C)) run(shift ? "COPYBASE" : "COPYCLIP");
    if (hit(ImGuiKey_X)) run("CUTCLIP");
    if (hit(ImGuiKey_V)) run(shift ? "PASTEBLOCK" : "PASTECLIP");
    if (hit(ImGuiKey_0)) clean_ = !clean_;
    if (hit(ImGuiKey_1)) prefs_.properties = !prefs_.properties;
    if (hit(ImGuiKey_2)) center_ = !center_;
    if (hit(ImGuiKey_4)) sheets_ = !sheets_;
    if (hit(ImGuiKey_3)) palettes_ = !palettes_;
    if (hit(ImGuiKey_9)) prefs_.commandLines = prefs_.commandLines > 1 ? 1 : 3;
    if (hit(ImGuiKey_Tab) && docs_.size() > 1) cur_ = (cur_ + (shift ? int(docs_.size()) - 1 : 1)) % int(docs_.size()), hot_.clear();
    if (hit(ImGuiKey_F4)) request({"close", "", {}});
    return;
  }
  if (popup) return;
  auto sug = !ses().busy() && !typed_.empty() ? Commands::instance().complete(typed_, 60) : std::vector<const Command*>{};
  if (hit(ImGuiKey_Backspace, true) && !typed_.empty()) {
    while (!typed_.empty() && (typed_.back() & 0xC0) == 0x80) typed_.pop_back();
    if (!typed_.empty()) typed_.pop_back();
  }
  if (hit(ImGuiKey_Delete) && !ses().busy() && !ses().selection.empty()) run("ERASE");
  if (hit(ImGuiKey_Tab) && !typed_.empty() && ses().busy() && ses().ask() && ses().ask()->base && typed_.find('<') == std::string::npos) typed_ = (prefs_.dyn || typed_[0] == '@' ? "" : "@") + typed_ + "<";   // length, then angle
  else if (hit(ImGuiKey_Tab) && !sug.empty()) typed_ = sug[std::size_t(std::max(0, suggestAt_))]->name, suggestAt_ = -1;
  else if (hit(ImGuiKey_Tab) && typed_.empty()) pressTab();
  const bool up = hit(ImGuiKey_UpArrow, true), down = hit(ImGuiKey_DownArrow, true);
  if ((up || down) && !sug.empty() && historyAt_ < 0) suggestAt_ = std::clamp(suggestAt_ + (down ? 1 : -1), -1, int(sug.size()) - 1);
  else if ((up || down) && !history_.empty()) {
    if (historyAt_ < 0) historyAt_ = int(history_.size());
    historyAt_ = std::clamp(historyAt_ + (down ? 1 : -1), 0, int(history_.size()));
    typed_ = historyAt_ < int(history_.size()) ? history_[std::size_t(historyAt_)] : "";
  }
  bool enter = hit(ImGuiKey_Enter) || hit(ImGuiKey_KeypadEnter);
  for (ImWchar c : io.InputQueueCharacters) {
    const bool lisp = !ses().busy() && !typed_.empty() && (typed_[0] == '(' || typed_[0] == '!');   // spaces belong to it
    if (c == ' ' && !ses().wantsText() && !lisp) { if (!editing_) submit(false); continue; }
    if (c < 32 || c == 127) continue;
    if (!editing_) typed(encode(char32_t(c)));
  }
  if (enter && !editing_) submit(true);
}

// An option with the letters that pick it in the accent colour.
static void optionWord(ImDrawList* dl, ImVec2 at, const std::string& k) {
  auto short_ = [](char c) { return std::isupper((unsigned char)c) || std::isdigit((unsigned char)c); };
  for (std::size_t i = 0, j; i < k.size(); i = j) {
    for (j = i; j < k.size() && short_(k[j]) == short_(k[i]);) ++j;
    const float x = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0, k.c_str(), k.c_str() + i).x;
    dl->AddText({at.x + x, at.y}, short_(k[i]) ? kAccent : kInk, k.c_str() + i, k.c_str() + j);
  }
}

// The options of a question in a small list that ends at `at`. True when one was clicked.
bool DraftUi::optionList(ImVec2 at, const std::vector<std::string>& keys) {
  ImGui::SetNextWindowPos({at.x, at.y - 4 * ui_}, ImGuiCond_Always, {0, 1});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * ui_, 6 * ui_});
  std::string pick;
  if (ImGui::Begin("##options", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    float wide = 0;
    for (auto& k : keys) wide = std::max(wide, ImGui::CalcTextSize(k.c_str()).x);
    for (auto& k : keys) {
      const ImVec2 o = ImGui::GetCursorScreenPos();
      if (ImGui::Selectable(("##" + k).c_str(), false, 0, {wide + 16 * ui_, 0})) pick = k;
      optionWord(ImGui::GetWindowDrawList(), {o.x + 6 * ui_, o.y}, k);
    }
  }
  ImGui::End();
  ImGui::PopStyleVar();
  if (pick.empty()) return false;
  auto& s = ses();
  print(s.prompt() + " " + pick);
  s.cursor = cursor_;
  s.text(pick);
  requests();
  return true;
}

void DraftUi::commandLine(ImVec2 p, ImVec2 size) {
  FixedWindow w("##command", p, size, IM_COL32(30, 34, 40, 255), {6 * ui_, 2 * ui_});
  auto* dl = ImGui::GetWindowDrawList();
  const float lh = ImGui::GetTextLineHeight() + 2 * ui_;
  // Drag the top edge for more lines.
  ImGui::SetCursorScreenPos({p.x, p.y - 1});
  ImGui::InvisibleButton("grow", {size.x, 5 * ui_});
  if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
  if (ImGui::IsItemActive()) prefs_.commandLines = std::clamp(int((p.y + size.y - ImGui::GetMousePos().y) / lh), 1, 20);
  dl->AddLine(p, {p.x + size.x, p.y}, kPanel, 2);
  const int shown = prefs_.commandLines - 1;
  float y = p.y + 5 * ui_;
  dl->PushClipRect(p, {p.x + size.x, p.y + size.y}, true);
  for (int i = std::max(0, int(log_.size()) - shown); i < int(log_.size()); ++i, y += lh) dl->AddText({p.x + 8 * ui_, y}, kDim, log_[std::size_t(i)].c_str());
  y = p.y + size.y - lh - 4 * ui_;
  dl->AddRectFilled({p.x + 4 * ui_, y - 2 * ui_}, {p.x + size.x - 4 * ui_, y + lh}, IM_COL32(42, 48, 57, 255), 3 * ui_);
  float x = p.x + 10 * ui_;
  auto put = [&](const std::string& s, ImU32 c) { dl->AddText({x, y}, c, s.c_str()); x += ImGui::CalcTextSize(s.c_str()).x; };
  auto& s = ses();
  if (!s.busy()) put(typed_.empty() && s.selection.empty() ? "Type a command" : "Command: ", kDim);
  else if (auto* a = s.ask()) {
    put(s.command()->name + "  ", kAccent);
    put(a->prompt, kInk);
    // Options that don't fit in the line stand in a list above it.
    float need = 60 * ui_;
    for (auto& k : a->keys) need += ImGui::CalcTextSize(k.c_str()).x + ImGui::CalcTextSize(" ").x;
    const bool list = x + need > p.x + size.x - 120 * ui_;
    if (list) {
      if (optionList({x, p.y}, a->keys)) { dl->PopClipRect(); return; }
      put(", from the list", kDim);
    } else if (!a->keys.empty()) {
      put(" or [", kDim);
      for (std::size_t i = 0; i < a->keys.size(); ++i) {
        if (i) put(" ", kDim);
        const std::string& k = a->keys[i];
        ImVec2 ts = ImGui::CalcTextSize(k.c_str());
        ImGui::SetCursorScreenPos({x - 2 * ui_, y});
        ImGui::PushID(int(i));
        bool hit = ImGui::InvisibleButton("k", {ts.x + 4 * ui_, lh});
        bool over = ImGui::IsItemHovered();
        ImGui::PopID();
        dl->AddRectFilled({x - 2 * ui_, y}, {x + ts.x + 2 * ui_, y + lh - 2 * ui_}, over ? kOn : IM_COL32(56, 66, 80, 255), 2 * ui_);
        optionWord(dl, {x, y}, k);
        x += ts.x;
        if (hit) { print(s.prompt() + " " + k); s.cursor = cursor_; s.text(k); requests(); dl->PopClipRect(); return; }
      }
      put("]", kDim);
    }
    if (!a->def.empty()) put(" <" + a->def + ">", kInk);
    put(": ", kInk);
  }
  // A long answer shows its end, where the next letter goes.
  const float room = p.x + size.x - 12 * ui_ - x, wide = ImGui::CalcTextSize(typed_.c_str()).x;
  if (wide > room) dl->PushClipRect({x, p.y}, {x + room + 2, p.y + size.y}, true), x -= wide - room;
  put(typed_, kInk);
  if (wide > room) dl->PopClipRect();
  if (std::fmod(ImGui::GetTime(), 1.0) < 0.6) dl->AddLine({x + 1, y + 1}, {x + 1, y + lh - 3}, kInk, ui_);
  dl->PopClipRect();
  if (!s.busy() && !typed_.empty() && historyAt_ < 0) suggest({p.x + 90 * ui_, p.y + size.y - lh - 10 * ui_});
}

// Commands that match what is typed, in a list that ends at `at`. A click runs one.
void DraftUi::suggest(ImVec2 at) {
  auto k = Commands::instance().complete(typed_, 60);
  if (k.empty()) return;
  const float lh = ImGui::GetTextLineHeight() + 4 * ui_, bw = 470 * ui_;
  const int shown = std::min(int(k.size()), 12);
  ImGui::SetNextWindowPos(at, ImGuiCond_Always, {0, 1});
  ImGui::SetNextWindowSize({bw, float(shown) * lh + 8 * ui_});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4 * ui_, 4 * ui_});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
  const draft::Command* pick = nullptr;
  if (ImGui::Begin("##suggest2d", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    auto* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < int(k.size()); ++i) {
      const ImVec2 o = ImGui::GetCursorScreenPos();
      ImGui::PushID(i);
      if (ImGui::Selectable("##c", i == suggestAt_, ImGuiSelectableFlags(ImGuiSelectableFlags_SelectOnClick), {0, lh})) pick = k[std::size_t(i)];
      ImGui::PopID();
      if (i == suggestAt_ && !ImGui::IsItemVisible()) ImGui::SetScrollHereY();
      const auto& c = *k[std::size_t(i)];
      dl->AddText({o.x + 4 * ui_, o.y + 2 * ui_}, kInk, (c.name + (c.aliases.empty() ? "" : "  (" + c.aliases[0] + ")")).c_str());
      dl->AddText({o.x + 190 * ui_, o.y + 2 * ui_}, kDim, c.help.c_str());
    }
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
  if (pick) typed_.clear(), suggestAt_ = -1, run(pick->name);
}

// ---- status bar --------------------------------------------------------------------------------------------------

void DraftUi::statusBar(ImVec2 p, ImVec2 size) {
  FixedWindow w("##status", p, size, kBar);
  auto* dl = ImGui::GetWindowDrawList();
  std::string c = ses().pt(cursor_);
  dl->AddText({p.x + 10 * ui_, p.y + (size.y - ImGui::GetFontSize()) / 2}, kInk, c.c_str());
  float x = p.x + 230 * ui_;
  struct T { const char* icon; const char* tip; bool* v; int tab; };
  T ts[] = {{"SNAP", "Snap to spacing (F9)", &prefs_.snap, 0}, {"GRID", "Grid (F7)", &prefs_.grid, 0}, {"ORTHO", "Ortho (F8)", &prefs_.ortho, -1}, {"POLAR", "Polar tracking (F10)", &prefs_.polar, 1},
            {"OSNAP", "Object snap (F3)", &prefs_.osnap, 2}, {"OTRACK", "Object snap tracking (F11)", &prefs_.otrack, 2}, {"DYN", "Dynamic input (F12)", &prefs_.dyn, 3}, {"LWT", "Show line weights", &prefs_.lwt, -1},
            {"QP", "Quick properties", &prefs_.qp, -1}};
  for (auto& t : ts) {
    ImGui::SetCursorScreenPos({x, p.y + 2 * ui_});
    if (iconButton(t.icon, t.icon, "", {28 * ui_, 22 * ui_}, *t.v, std::string(t.tip) + (t.tab >= 0 ? "\nRight-click for settings" : ""), 0)) {
      *t.v = !*t.v;
      if (t.v == &prefs_.ortho && prefs_.ortho) prefs_.polar = false;
      if (t.v == &prefs_.polar && prefs_.polar) prefs_.ortho = false;
    }
    if (ImGui::IsMouseClicked(1) && ImGui::IsMouseHoveringRect({x, p.y}, {x + 28 * ui_, p.y + size.y})) {
      if (t.v == &prefs_.osnap || t.v == &prefs_.otrack) ImGui::OpenPopup("snaps");
      else if (t.v == &prefs_.polar) ImGui::OpenPopup("polar");
      else if (t.tab >= 0) dsettings_ = true;
    }
    x += 30 * ui_;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8 * ui_, 8 * ui_});
  const ImVec2 above{0, p.y - 2 * ui_};                    // the small menus open upwards, clear of this bar
  // Only some kinds of objects can be picked
  ImGui::SetCursorScreenPos({x + 4 * ui_, p.y + 2 * ui_});
  if (iconButton("KINDS", "FILTER", "", {28 * ui_, 22 * ui_}, !ses().kinds.empty(), "Selection filter: which kinds of objects can be picked", 0)) ImGui::OpenPopup("kinds");
  ImGui::SetNextWindowPos({x, above.y}, ImGuiCond_Appearing, {0, 1});
  kindsPopup();
  ImGui::SetNextWindowPos({p.x + 350 * ui_, above.y}, ImGuiCond_Appearing, {0, 1});
  if (ImGui::BeginPopup("snaps")) {
    for (unsigned k : {SnapEnd, SnapMid, SnapCenter, SnapGeoCenter, SnapNode, SnapQuadrant, SnapIntersection, SnapExtension, SnapInsertion, SnapPerpendicular, SnapTangent, SnapNearest, SnapAppInt, SnapParallel}) {
      bool on = prefs_.snapMask & k;
      ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
      if (ImGui::MenuItem(snapName(Snap(k)), nullptr, on)) prefs_.snapMask ^= k;
      ImGui::PopItemFlag();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Settings...")) dsettings_ = true;
    ImGui::EndPopup();
  }
  ImGui::SetNextWindowPos({p.x + 320 * ui_, above.y}, ImGuiCond_Appearing, {0, 1});
  if (ImGui::BeginPopup("polar")) {
    for (double a : {90., 45., 30., 22.5, 18., 15., 10., 5.}) {
      std::string t = formatLength(a, 2, 1) + "\xC2\xB0";
      if (ImGui::MenuItem(t.c_str(), nullptr, prefs_.polarStep == a)) prefs_.polarStep = a, prefs_.polar = true, prefs_.ortho = false;
    }
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
  // On the right: space, scale of the picked viewport, clean screen.
  float rx = p.x + size.x - 34 * ui_;
  ImGui::SetCursorScreenPos({rx, p.y + 2 * ui_});
  if (iconButton("clean", "CLEAN", "", {28 * ui_, 22 * ui_}, clean_, "Clean screen (Ctrl+0)", 0)) clean_ = !clean_;
  std::string sp = d().port ? "MODEL, through a viewport" : d().db.space.empty() ? "MODEL" : "PAPER";
  if (auto& u = d().db.tables().ucs; !u.plain()) sp = "UCS " + (u.name.empty() ? std::string("own") : u.name) + "    " + sp;
  const auto count = d().db.order().size();
  std::string info = std::to_string(count) + (count == 1 ? " object" : " objects");
  if (!ses().selection.empty()) info = std::to_string(ses().selection.size()) + " selected of " + info;
  std::string t = info + "    " + d().db.tables().insunits + "    " + sp;
  ImVec2 tw = ImGui::CalcTextSize(t.c_str());
  dl->AddText({rx - tw.x - 12 * ui_, p.y + (size.y - ImGui::GetFontSize()) / 2}, kDim, t.c_str());
}

bool DraftUi::handles(const std::string& path) {
  auto e = lower(fromPath(u8path(path).extension()));
  return e == ".dwg" || e == ".dxf" || e == ".akd";
}

}  // namespace ak::app
