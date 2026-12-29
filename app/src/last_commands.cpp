// Window commands from the end of Rhino's list: ways of the gumball, a photo behind a view and a
// camera that matches it, toolbars and menus, swapped views, scripts and other programs.
#include "app.hpp"
#include "draft/ui.hpp"
#include "file_dialog.hpp"
#include "layers_panel.hpp"
#include "materials_panel.hpp"
#include "render_tools.hpp"

#include <akriti/annotation.hpp>
#include <akriti/layers.hpp>
#include <akriti/pictures.hpp>
#include <akriti/subd.hpp>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace ak::app {

std::optional<std::string> readText(const std::string& path);   // toolbars_ui.cpp
bool writeText(const std::string& path, const std::string& text);

namespace {
std::string low(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

// How a camera is turned to make model points fall on places of the picture (parts of its width
// and height). Newton steps with damping over place, turn, roll and opening angle.
double fitCamera(render::Camera& cam, const std::vector<Vec3>& model, const std::vector<std::array<double, 2>>& at, double w, double h) {
  using P = std::array<double, 7>;   // eye, yaw, pitch, roll, fov
  auto put = [&](const P& p) {
    render::Camera c = cam;
    c.kind = render::ViewKind::Perspective, c.parallel = false;
    c.yawDeg = p[3], c.pitchDeg = p[4], c.rollDeg = p[5], c.fovYDeg = p[6];
    c.target = {0, 0, 0};
    const Vec3 off = c.eye();
    c.target = Vec3{p[0], p[1], p[2]} - off;
    return c;
  };
  auto errors = [&](const P& p) {
    const render::Camera c = put(p);
    std::vector<double> e;
    for (std::size_t i = 0; i < model.size(); ++i) {
      double x = 0, y = 0;
      const bool ok = c.project(model[i], w, h, x, y);
      e.push_back(ok ? x / h - at[i][0] * w / h : 10), e.push_back(ok ? y / h - at[i][1] : 10);
    }
    return e;
  };
  auto sum = [](const std::vector<double>& e) {
    double s = 0;
    for (double x : e) s += x * x;
    return s;
  };
  Vec3 mid;
  for (auto& p : model) mid += p * (1.0 / double(model.size()));
  double size = 1;
  for (auto& p : model) size = std::max(size, (p - mid).length());
  P best{};
  double least = 1e300;
  // From several sides: a view matched from the wrong side ends in the wrong place.
  std::vector<P> starts{{cam.eye().x, cam.eye().y, cam.eye().z, cam.yawDeg, cam.pitchDeg, cam.rollDeg, cam.fovYDeg}};
  for (int side = 0; side < 8; ++side)
    for (double pitch : {12.0, 40.0}) {
      render::Camera c = cam;
      c.kind = render::ViewKind::Perspective, c.parallel = false;
      c.target = mid, c.distance = 5 * size, c.yawDeg = side * 45, c.pitchDeg = pitch, c.rollDeg = 0, c.fovYDeg = 35;
      starts.push_back({c.eye().x, c.eye().y, c.eye().z, c.yawDeg, c.pitchDeg, 0, 35});
    }
  for (P p : starts) {
    double damp = 1e-2, now = sum(errors(p));
    for (int it = 0; it < 120 && damp < 1e12; ++it) {
      const auto e = errors(p);
      const double step[7] = {size * 1e-5, size * 1e-5, size * 1e-5, 1e-4, 1e-4, 1e-4, 1e-4};
      std::array<std::vector<double>, 7> J;
      for (int k = 0; k < 7; ++k) {
        P a = p, b = p;
        a[std::size_t(k)] += step[k], b[std::size_t(k)] -= step[k];
        auto ea = errors(a), eb = errors(b);
        for (std::size_t i = 0; i < ea.size(); ++i) ea[i] = (ea[i] - eb[i]) / (2 * step[k]);
        J[std::size_t(k)] = ea;
      }
      double m[7][8] = {};
      for (int r = 0; r < 7; ++r) {
        for (int c = 0; c < 7; ++c)
          for (std::size_t i = 0; i < e.size(); ++i) m[r][c] += J[std::size_t(r)][i] * J[std::size_t(c)][i];
        for (std::size_t i = 0; i < e.size(); ++i) m[r][7] -= J[std::size_t(r)][i] * e[i];
      }
      for (int r = 0; r < 7; ++r) m[r][r] = m[r][r] * (1 + damp) + 1e-15;
      bool bad = false;
      for (int c = 0; c < 7 && !bad; ++c) {
        int q = c;
        for (int r = c; r < 7; ++r)
          if (std::abs(m[r][c]) > std::abs(m[q][c])) q = r;
        std::swap(m[c], m[q]);
        if (std::abs(m[c][c]) < 1e-300) bad = true;
        for (int r = 0; r < 7 && !bad; ++r)
          if (r != c) {
            const double f = m[r][c] / m[c][c];
            for (int k = c; k < 8; ++k) m[r][k] -= f * m[c][k];
          }
      }
      if (bad) break;
      P next = p;
      for (int k = 0; k < 7; ++k) next[std::size_t(k)] += m[k][7] / m[k][k];
      next[4] = std::clamp(next[4], -89.0, 89.0), next[6] = std::clamp(next[6], 4.0, 120.0);
      const double then = sum(errors(next));
      if (then < now) {
        const bool done = now - then < 1e-14;
        p = next, now = then, damp = std::max(1e-9, damp * 0.2);
        if (done) break;
      } else {
        damp *= 5;
      }
    }
    if (now < least) least = now, best = p;
  }
  render::Camera c = put(best);
  // Look at the middle of the points, so orbiting turns about them.
  const Vec3 eye = c.eye();
  const double depth = (mid - eye).dot(c.forward());
  if (depth > 0) c.distance = depth, c.target = eye + c.forward() * depth;
  c.sceneRadius = cam.sceneRadius, c.customCPlane = cam.customCPlane;
  cam = c;
  return std::sqrt(least / double(model.size()));
}
}  // namespace

// The photo behind a view: as tall as the view and in its middle, whatever the camera does.
void App::photoBehind(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, ImVec2 size) {
  auto it = photos_.find(v.title);
  if (it == photos_.end() || !it->second->view()) return;
  it->second->tidy();
  const float w = float(it->second->width()), h = float(it->second->height()), f = std::min(size.x / w, size.y / h);
  const ImVec2 a{p0.x + (size.x - w * f) / 2, p0.y + (size.y - h * f) / 2};
  dl->AddRectFilled(p0, {p0.x + size.x, p0.y + size.y}, IM_COL32(70, 70, 70, 255));
  dl->AddImage(ImTextureRef(ImTextureID(it->second->view())), a, {a.x + w * f, a.y + h * f});
}

bool App::placePhoto(ViewPanel& v, const std::string& path, bool gray) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream s;
  s << in.rdbuf();
  const std::string b = s.str();
  std::string why;
  auto pic = pictures::decode(b, &why);
  if (!pic) return print("Could not read the picture " + path + ": " + why), false;
  int w = pic->width, h = pic->height;
  std::vector<std::uint8_t> px = std::move(pic->rgba);
  // No larger than what graphics cards take.
  while (w > 4096 || h > 4096) {
    std::vector<std::uint8_t> q(std::size_t(w / 2) * std::size_t(h / 2) * 4);
    for (int y = 0; y < h / 2; ++y)
      for (int x = 0; x < w / 2; ++x)
        for (int c = 0; c < 4; ++c) {
          auto at = [&](int i, int j) { return int(px[(std::size_t(j) * std::size_t(w) + std::size_t(i)) * 4 + std::size_t(c)]); };
          q[(std::size_t(y) * std::size_t(w / 2) + std::size_t(x)) * 4 + std::size_t(c)] = std::uint8_t((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1)) / 4);
        }
    px.swap(q), w /= 2, h /= 2;
  }
  if (gray)
    for (std::size_t i = 0; i + 3 < px.size(); i += 4) px[i] = px[i + 1] = px[i + 2] = std::uint8_t((px[i] * 30 + px[i + 1] * 59 + px[i + 2] * 11) / 100);
  auto& to = photos_[v.title];
  if (!to) to = std::make_unique<ScreenPicture>();
  to->put(gpu_, px, w, h);
  return true;
}

// PerspectiveMatch has its points: turn the camera.
void App::matchPerspective() {
  const auto pairs = std::exchange(matchPairs(), {});
  if (pairs.size() < 12) return;
  ViewPanel& v = views_[std::size_t(activeView_)];
  const double w = std::max(1.f, v.size.x), h = std::max(1.f, v.size.y);
  std::vector<Vec3> model;
  std::vector<std::array<double, 2>> at;
  for (std::size_t i = 0; i + 1 < pairs.size(); i += 2) {
    double x, y;
    if (!v.cam.project(pairs[i + 1], w, h, x, y)) continue;
    model.push_back(pairs[i]), at.push_back({x / w, y / h});
  }
  if (model.size() < 6) return print("Fewer than six of the places could be used");
  saveView(v);
  const double off = fitCamera(v.cam, model, at, w, h) * h;
  char b[160];
  std::snprintf(b, sizeof b, "The camera matches the picture; the points lie %.1f screen dots off on average%s", off, off > 15 ? ". Try points spread further over the picture and in depth" : "");
  print(b);
}

void App::toolbarPopup() {
  if (!popupBar_.empty() && !ImGui::IsPopupOpen("##toolbarpopup") && popupBarNew_) ImGui::OpenPopup("##toolbarpopup"), popupBarNew_ = false;
  if (!ImGui::BeginPopup("##toolbarpopup")) return;
  std::string run;
  ImGui::TextDisabled("%s", popupBar_.c_str());
  const auto names = toolbarCommands(popupBar_);
  ImGui::BeginChild("##tools", {260 * uiPx(), std::min(420.f * uiPx(), float(names.size()) * ImGui::GetTextLineHeightWithSpacing() + 8)});
  for (auto& n : names)
    if (ImGui::Selectable(n.c_str())) run = n;
  ImGui::EndChild();
  if (!run.empty()) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
  if (!run.empty()) runCommandLine(run);
}

void App::linetypeWindow() {
  if (!showLinetypes_) return;
  ImGui::SetNextWindowSize({280 * uiPx(), 380 * uiPx()}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos({ImGui::GetMainViewport()->GetCenter().x, 230 * uiPx()}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Linetypes", &showLinetypes_)) {
    ImGui::TextWrapped(doc_.selection().empty() ? "Select objects, then click a linetype to give it to them." : "Click a linetype to give it to the selected objects.");
    std::string picked;
    if (ImGui::Selectable("By layer") && !doc_.selection().empty()) picked = "ByLayer";
    std::string current;
    linetypeList(doc_, current, picked);
    if (!picked.empty() && !doc_.selection().empty()) runCommandLine("SetLinetype sel enter \"" + picked + "\"");
    bool on = linetypeDisplay_;
    if (ImGui::Checkbox("Show dashes in the views", &on)) runCommandLine("LinetypeDisplay");
  }
  ImGui::End();
}

bool App::lastCommand(const std::string& line) {
  std::stringstream ss(line);
  std::string h;
  ss >> h;
  h = low(h);
  std::string rest;
  std::getline(ss, rest);
  rest.erase(0, rest.find_first_not_of(' '));
  if (rest.size() > 1 && rest.front() == '"' && rest.back() == '"') rest = rest.substr(1, rest.size() - 2);
  const std::string r = low(rest);
  auto say = [&](const std::string& s) { return print(s), true; };
  auto flip = [&](bool& b, const std::string& what) {
    b = r == "on" || r == "yes" ? true : r == "off" || r == "no" ? false : !b;
    savePrefs();
    return say(what + (b ? ": on" : ": off"));
  };

  // ---- gumball
  if (h == "gumballautoreset") {
    flip(gumballReset_, "The gumball goes back to its own directions after each change");
    gumball_.turnedFor.clear();
    return true;
  }
  if (h == "gumballdynamicrelocate") return gumballRelocateNext_ = true, say("Drag the gumball where you want it; its objects stay");
  if (h == "gumballscalemode") {
    gumballSizes_ = r.empty() ? !gumballSizes_ : r[0] == 'a';
    savePrefs();
    return say(gumballSizes_ ? "A value typed at a scale square is the new size in mm" : "A value typed at a scale square is a factor");
  }
  if (h == "dragcopy") return flip(dragCopies_, "Dragging an object leaves the original and moves a copy; tap Alt to turn it round");

  // ---- views
  ViewPanel& v = views_[std::size_t(activeView_)];
  if (h == "swapview") {
    int to = -1;
    for (std::size_t i = 0; i < views_.size(); ++i)
      if (int(i) != activeView_ && (r.empty() ? std::any_of(panes_.begin(), panes_.end(), [&](auto& p) { return p.view == int(i); }) : low(views_[i].title).rfind(r, 0) == 0)) {
        to = int(i);
        break;
      }
    if (to < 0) return say(r.empty() ? "There is no other view to swap with" : "No view called " + rest);
    ViewPanel& o = views_[std::size_t(to)];
    std::swap(v.cam, o.cam), std::swap(v.title, o.title), std::swap(v.opt, o.opt), std::swap(v.camUndo, o.camUndo), std::swap(v.camRedo, o.camRedo);
    return say(v.title + " and " + o.title + " have changed places");
  }
  if (h == "shadeselected") {
    if (doc_.selection().empty()) return say("Select objects first");
    bool all = true;
    for (auto id : doc_.selection()) all = all && doc_.get(id)->plot.display == "Shaded";
    runCommandLine(std::string("SetObjectDisplayMode sel enter ") + (all ? "UseView" : "Shaded"));
    return true;
  }
  if (h == "backgroundbitmap" || h == "wallpaper") {
    const std::string what = r.substr(0, r.find(' '));
    if (what == "remove") return say(photos_.erase(v.title) ? "The picture behind " + v.title + " is gone" : "There is no picture behind " + v.title);
    const bool gray = what == "gray";
    std::string path = gray || what == "place" ? (rest.find(' ') == std::string::npos ? "" : rest.substr(rest.find(' ') + 1)) : rest;
    if (path.empty()) path = openFileDialog("Picture behind the view", {{"Pictures", pictures::extensions()}});
    if (path.empty()) return nativeDialogsAvailable() ? true : say("BackgroundBitmap <picture>, Gray <picture> or Remove");
    if (placePhoto(v, path, gray)) print("The picture is behind " + v.title + " and stays still while you turn the view. PerspectiveMatch turns the camera to it; BackgroundBitmap Remove takes it away.");
    return true;
  }

  // ---- toolbars and menus
  if (h == "menus") return flip(menus_, "Menus along the top (type Menus again to change it)");
  if (h == "toolbarreset") {
    menus_ = leftBar_ = rightBar_ = snapBar_ = true, bars() = standardBars(persona_ == Persona::Bim, named_), barsMoved_ = true;
    stacks_ = usualStacks(), panelSplit_ = 0.45;
    saveBars();
    savePrefs();
    return say("Menus, toolbars and panels are back where they were at first");
  }
  if (h == "selnamedviewwidget") {
    const auto& notes = doc_.state().notes;
    if (!viewWidgets_ && std::none_of(notes.begin(), notes.end(), [](auto& n) { return n.first.rfind("view:", 0) == 0; })) return say("There are no named views; NamedView Save <name> keeps one");
    viewWidgets_ = !viewWidgets_, viewWidgetHot_.clear();
    return say(viewWidgets_ ? "Each named view shows where it looks from. Click a name to go there; the same command hides them." : "The named views are hidden again");
  }
  if (h == "exportruifile") {
    const std::string p = !rest.empty() ? rest : saveFileDialog("Save the toolbars", {{AK_APP_NAME " toolbars", {"json"}}}, AK_APP_SLUG "-toolbars.json");
    if (p.empty()) return true;
    writeText(p, bars().text());
    return say(std::filesystem::exists(p) ? "The toolbars are saved in " + std::filesystem::path(p).filename().string() + "; ImportToolbars reads them" : "That file could not be written");
  }
  if (h == "importtoolbars") {
    const std::string p = !rest.empty() ? rest : openFileDialog("Toolbars to take", {{AK_APP_NAME " toolbars", {"json"}}});
    if (p.empty()) return true;
    const auto text = readText(p);
    if (!text || !bars().read(*text, standardBars(persona_ == Persona::Bim, named_))) return say("That file holds no " AK_APP_NAME " toolbars; nothing changed");
    barsMoved_ = true;
    saveBars();
    return say("The toolbars are as in that file. ToolbarReset brings the first ones back.");
  }
  if (h == "acadschemes") {
    if (!r.empty()) dxfScheme_ = r[0] == 'f' ? 1 : r[0] == 'c' ? 2 : 0;
    savePrefs();
    return say(std::string("DXF files follow curves to within ") + (dxfScheme_ == 1 ? "0.001" : dxfScheme_ == 2 ? "0.1" : "0.01") + " mm");
  }
  if (h == "toolbarlock") {
    bars().locked = r.rfind('y', 0) == 0 || (r.rfind('n', 0) != 0 && !bars().locked);
    saveBars();
    return say(bars().locked ? "The toolbars are locked in place; ToolbarLock again to move them" : "The toolbars can be dragged");
  }
  if (h == "popuptoolbar") {
    if (rest.empty() || toolbarCommands(rest).empty()) return say(rest.empty() ? "PopupToolbar <name>, such as Curve Tools" : "No toolbar called " + rest);
    popupBar_ = rest, popupBarNew_ = true;
    return true;
  }
  if (h == "containers") {
    if (r == "left") leftBar_ = !leftBar_;
    else if (r == "right") rightBar_ = !rightBar_;
    else leftBar_ = rightBar_ = r == "show" || (r != "hide" && !(leftBar_ && rightBar_));
    savePrefs();
    return say(std::string("Tools on the left: ") + (leftBar_ ? "shown" : "hidden") + ". Panels on the right: " + (rightBar_ ? "shown" : "hidden"));
  }
  if (h == "linetypes") return showLinetypes_ = true, true;
  if (h == "contentfilter") return materialsUi_->showLibrary(rest), true;
  if (h == "downloadlibrarytextures") return materialsUi_->showLibrary(""), say("The library's textures come with " AK_APP_NAME "; there is nothing to download");
  if (h == "selmappingwidget") return runCommandLine("MappingWidget"), true;
  if (h == "decimalpoint") {
    std::string name = doc_.state().annotationStyle.empty() ? "Default" : doc_.state().annotationStyle;
    AnnotationStyle st{name, {}};
    if (auto* own = annotation::find(doc_, name)) st = *own;
    const auto now = annotation::settings(doc_, name);
    const bool comma = r.empty() ? !(now.count("DecimalMark") && now.at("DecimalMark") == "Comma") : r[0] == 'c';
    st.set["DecimalMark"] = comma ? "Comma" : "Point";
    annotation::put(doc_, st);
    return say(std::string("Dimensions in the style ") + name + " are written with a decimal " + (comma ? "comma" : "point"));
  }

  // ---- scripts and programs
  if (h == "loadscript" || h == "runscript") {
#if AKRITI_HAVE_PYTHON
    if (!rest.empty() && low(std::filesystem::path(rest).extension().string()) != ".py") return say("Only Python scripts (.py) run here");
    return moreCommand("RunPythonScript" + (rest.empty() ? "" : " " + rest));
#else
    return say("This version has no Python in it; ReadCommandFile runs a text file of commands");
#endif
  }
  if (h == "run") {
    if (rest.empty()) rest = openFileDialog("Open with Windows", {{"All files", {"*"}}});
    if (rest.empty()) return nativeDialogsAvailable() ? true : say("Run <file, folder or address>");
    openWithSystem(rest);
    return true;
  }
  if (h == "reset") {
    if (r.rfind('y', 0) != 0) return say("Nothing was changed");
    snaps_ = SnapSettings{}, selFilter_ = SelectionFilter{}, prefs_ = Prefs{};
    prefsChanged();
    menus_ = leftBar_ = rightBar_ = snapBar_ = crosshair_ = gumballOn_ = gumballReset_ = lightTheme_ = true;
    stacks_ = usualStacks(), panelSplit_ = 0.45;
    gumballDynamic_ = gumballSizes_ = dragCopies_ = gradient_ = worldCoords_ = false;
    gumballAlign_ = GumballAlign::Object, smartTrack_ = true, dragSelectedOnly_ = false;
    track_ = {}, gumballHandles_ = {}, gumballSnappy_ = gumballTips_ = true, gumballMerge_ = gumballOrbit_ = false;
    gumballRadius_ = 90, gumballStrength_ = 100, gumballPlaneAngle_ = 50;
    applyFilterChange();
    savePrefs();
    return say("Snaps, filters, gumball, toolbars and panels are as they were at first. Your keys and macros are kept.");
  }
  return false;
}

// Where each named view looks from, with its name; a click on the name goes there.
void App::namedViewWidgets(ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) {
  const float u = uiPx();
  const ImVec2 m = ImGui::GetIO().MousePos;
  const bool here = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  if (viewWidgetIn_ == index || !here) viewWidgetHot_ = viewWidgetIn_ == index ? "" : viewWidgetHot_;
  auto at = [&](const Vec3& p, ImVec2& out) {
    double x, y;
    if (!v.cam.project(p, pw, ph, x, y)) return false;
    out = {float(p0.x + x / scale), float(p0.y + y / scale)};
    return true;
  };
  const ImU32 line = IM_COL32(200, 90, 200, 255);
  std::string go;
  for (auto& [key, text] : doc_.state().notes) {
    if (key.rfind("view:", 0) != 0) continue;
    render::Camera c = v.cam;
    if (!cameraFromText(text, c)) continue;
    const Vec3 eye = c.eye();
    const double hh = c.perspective() ? c.distance * std::tan(c.fovYDeg * 3.14159265358979 / 360) : c.orthoHeight / 2;
    const Vec3 r = c.right() * (hh * 0.45), up = c.up() * (hh * 0.3), mid = eye + (c.target - eye) * 0.3;   // the first part of what it sees
    const Vec3 q[4] = {mid - r - up, mid + r - up, mid + r + up, mid - r + up};
    ImVec2 e, s[4];
    const bool seen = at(eye, e);
    bool all = true;
    for (int i = 0; i < 4; ++i) all = at(q[i], s[i]) && all;
    if (all)
      for (int i = 0; i < 4; ++i) {
        dl->AddLine(s[i], s[(i + 1) % 4], line, u);
        if (seen) dl->AddLine(e, s[i], line, u);
      }
    if (!seen) continue;
    // A name past the edge of the view waits at the edge.
    const std::string name = key.substr(5);
    const ImVec2 ts = ImGui::CalcTextSize(name.c_str()), box{ts.x + 10 * u, ts.y + 4 * u};
    const ImVec2 b{std::clamp(e.x + 6 * u, p0.x + 4 * u, std::max(p0.x + 4 * u, p0.x + float(pw) / scale - box.x - 4 * u)),
                   std::clamp(e.y - box.y / 2, p0.y + 28 * u, std::max(p0.y + 28 * u, p0.y + float(ph) / scale - box.y - 4 * u))};
    const bool hot = here && m.x >= b.x && m.x <= b.x + box.x && m.y >= b.y && m.y <= b.y + box.y;
    if (hot) viewWidgetHot_ = name, viewWidgetIn_ = index;
    if (hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) go = name;
    dl->AddRectFilled(b, {b.x + box.x, b.y + box.y}, hot ? IM_COL32(217, 115, 26, 255) : line, 3 * u);
    dl->AddText({b.x + 5 * u, b.y + 2 * u}, IM_COL32_WHITE, name.c_str());
  }
  if (go.empty()) return;
  if (!v.cam.perspective())   // not over the plan one looks at: in a perspective view, if one is open
    for (auto& p : panes_)
      if (views_[std::size_t(p.view)].cam.perspective()) activeView_ = p.view;
  viewCommand("NamedView Restore " + go);
}

}  // namespace ak::app
