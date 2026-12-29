// The Scenes panel and the Scene command: keep how the model looks now under a name, and go from one such scene to
// the next. What a scene holds is in akriti/scenes.hpp.
#include "app.hpp"

#include "motion.hpp"
#include "scene_path.hpp"
#include "scenes_panel.hpp"

#include <akriti/render/offscreen.hpp>

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace ak::app {

namespace {
constexpr ImU32 kOrange = IM_COL32(217, 115, 26, 255);
constexpr int kWide = 192, kHigh = 120;       // of a scene's picture

std::string lowercase(std::string s) {
  for (char& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string planeText(const Plane& p) {
  std::ostringstream s;
  s.precision(17);
  s << p.origin.x << ' ' << p.origin.y << ' ' << p.origin.z << ' ' << p.xAxis.x << ' ' << p.xAxis.y << ' ' << p.xAxis.z << ' ' << p.yAxis.x << ' ' << p.yAxis.y << ' ' << p.yAxis.z;
  return s.str();
}
std::optional<Plane> planeFrom(const std::string& text) {
  std::istringstream in(text);
  Plane p;
  if (in >> p.origin.x >> p.origin.y >> p.origin.z >> p.xAxis.x >> p.xAxis.y >> p.xAxis.z >> p.yAxis.x >> p.yAxis.y >> p.yAxis.z) return p;
  return std::nullopt;
}
// Whether two cameras see the same; what is only worked out for them, such as the size of the model, may differ.
bool sameView(const render::Camera& a, render::Camera b) {
  b.sceneRadius = a.sceneRadius, b.customCPlane = a.customCPlane;
  return a == b;
}
}  // namespace

// ---- a view as a scene, and back -------------------------------------------------------------------

scenes::Look App::sceneLook(const ViewPanel& v) const {
  scenes::Look k;
  k.mode = v.opt.rendered ? "Rendered" : !v.opt.shaded ? "Wireframe" : v.opt.xray ? "Ghosted" : "Shaded";
  k.grid = v.opt.grid, k.axes = v.opt.axes, k.edges = v.opt.edges, k.shadows = v.opt.shadows, k.ground = v.opt.groundPlane;
  return k;
}

// The parts of a scene as they are in a view now; what it is called and what it brings back stay.
void App::sceneTake(const ViewPanel& v, scenes::Scene& s) {
  scenes::take(doc_, s);
  s.camera = saveCameraText(v.cam), s.look = sceneLook(v);
  s.plane = planeText(v.cam.cplane());
  s.picture = scenePicture(v.cam, styled(v));
}

// A small picture of the model from a camera, as JPEG.
std::string App::scenePicture(const render::Camera& cam, render::DisplayOptions o) {
  auto& s = *scenes_;
  if (!s.small) s.small = std::make_unique<render::ViewportRenderer>(gpu_, cache_);
  o.grid = o.axes = o.showSelection = o.showHidden = o.transparent = false;
  o.waitForTextures = false, o.sharpness = 1, o.refine = 0, o.live = nullptr;
  o.fine = 0;                                  // the finer meshes are of no use at this size
  // Twice as large and then halved, or lines would be thick.
  s.small->resize(kWide * 2, kHigh * 2);
  s.small->render(doc_, cam, o);
  const auto big = s.small->readPixels();
  if (big.size() < std::size_t(kWide) * 2 * kHigh * 2 * 4) return {};
  std::vector<std::uint8_t> px(std::size_t(kWide) * kHigh * 4, 255);
  for (int y = 0; y < kHigh; ++y)
    for (int x = 0; x < kWide; ++x)
      for (int c = 0; c < 3; ++c) {
        auto at = [&](int i, int j) { return int(big[(std::size_t(2 * y + j) * kWide * 2 + std::size_t(2 * x + i)) * 4 + std::size_t(c)]); };
        px[(std::size_t(y) * kWide + std::size_t(x)) * 4 + std::size_t(c)] = std::uint8_t((at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1) + 2) / 4);
      }
  const auto file = render::encodeJpeg(px, kWide, kHigh, 85);
  return {file.begin(), file.end()};
}

// The model view that scenes are taken from and shown in: the active one. A scene in perspective goes to a
// perspective view when one is open, not over the plan one happens to be in.
int App::sceneView(bool perspective) const {
  int k = modelView(activeView_) ? activeView_ : -1;
  if (k >= 0 && (!perspective || views_[std::size_t(k)].cam.kind == render::ViewKind::Perspective)) return k;
  for (auto& p : panes_)
    if (modelView(p.view) && views_[std::size_t(p.view)].cam.kind == render::ViewKind::Perspective) return p.view;
  if (k >= 0) return k;
  return panes_.empty() ? 3 : panes_.front().view;
}

bool App::sceneSave(const std::string& name) {
  auto& st = *scenes_;
  try {
    const std::string before = st.current;
    scenes::Scene s;
    if (auto was = scenes::get(doc_, name)) {
      s = *was;
      if (s.layers.empty()) s.keep = scenes::kAll;   // a named view becomes a whole scene
    }
    s.name = name;
    ViewPanel& v = views_[std::size_t(sceneView(false))];
    if (v.fitPending && v.size.x > 4 && v.size.y > 4) v.cam.zoomExtents(doc_.boundingBox(), double(v.size.x) / v.size.y), v.fitPending = false;   // asked for, not drawn yet
    sceneTake(v, s);
    scenes::put(doc_, s, before);
    st.current = name, st.reveal = true;
    return true;
  } catch (const std::exception& e) {
    print(e.what());
    return false;
  }
}

bool App::sceneGo(const std::string& name, bool quiet) {
  auto& st = *scenes_;
  const auto s = scenes::get(doc_, name);
  if (!s) return false;
  render::Camera to;
  const bool camera = (s->keep & scenes::kCamera) && cameraFromText(s->camera, to);
  const int k = sceneView(camera && to.kind == render::ViewKind::Perspective);
  ViewPanel& v = views_[std::size_t(k)];
  if (!camera) to = v.cam;
  activeView_ = k;
  try {
    scenes::apply(doc_, *s, quiet);
  } catch (const std::exception& e) {
    print(e.what());
  }
  if (s->keep & scenes::kLook) {
    auto& o = v.opt;
    o.rendered = s->look.mode == "Rendered", o.shaded = s->look.mode != "Wireframe", o.xray = s->look.mode == "Ghosted";
    o.grid = s->look.grid, o.axes = s->look.axes, o.edges = s->look.edges, o.shadows = s->look.shadows, o.groundPlane = s->look.ground;
  }
  to.customCPlane = v.cam.customCPlane, to.sceneRadius = v.cam.sceneRadius;
  if (s->keep & scenes::kPlane)
    if (const auto p = planeFrom(s->plane)) {
      render::Camera own = to;   // the view's own plane needs no saying
      own.customCPlane.reset();
      const Plane usual = own.cplane();
      to.customCPlane = (usual.origin - p->origin).length() < 1e-9 && (usual.xAxis - p->xAxis).length() < 1e-9 && (usual.yAxis - p->yAxis).length() < 1e-9 ? std::nullopt : std::optional<Plane>(*p);
    }
  st.current = name, st.going = false;
  if (camera) v.fitPending = false;
  st.view = k, st.stood = to;
  if (!(v.cam == to)) {
    if (!st.playing) saveView(v);
    const double takes = motion::on() ? scenes::pace(doc_).change : 0;
    if (takes > 0 && camera) {
      st.going = true, st.from = st.at = v.cam, st.to = to, st.since = ImGui::GetTime(), st.takes = takes;
      v.cam.customCPlane = st.from.customCPlane = st.at.customCPlane = to.customCPlane;
    } else {
      v.cam = to;
    }
    v.title = render::viewName(to.kind);
  }
  st.stands = ImGui::GetTime() + (st.going ? st.takes : 0);
  return true;
}

// Every frame: moves the view along, and goes on to the next scene while they are played.
void App::sceneFrame() {
  auto& st = *scenes_;
  if (st.going) {
    ViewPanel& v = views_[std::size_t(st.view)];
    if (!sameView(v.cam, st.at)) {   // turned by hand meanwhile: it is the person's now
      st.going = st.playing = false;
    } else {
      const double t = (ImGui::GetTime() - st.since) / st.takes;
      v.cam = st.at = cameraBetween(st.from, st.to, t);
      if (t >= 1) v.cam = st.to, st.going = false;
    }
  } else if (st.playing) {
    if (!sameView(views_[std::size_t(st.view)].cam, st.stood)) st.playing = false;   // turned by hand
    else if (ImGui::GetTime() - st.stands >= scenes::pace(doc_).wait) {
      const std::string next = scenes::beside(doc_, st.current, 1, true);
      if (next.empty() || next == st.current || !sceneGo(next, true)) st.playing = false;
    }
  }
  if (st.moving() && ImGui::IsKeyPressed(ImGuiKey_Escape)) st.playing = false;
}

// ---- the command -----------------------------------------------------------------------------------

bool App::sceneCommand(const std::string& line) {
  std::istringstream in(line);
  std::string head, act, name;
  in >> head >> act;
  std::getline(in >> std::ws, name);
  head = lowercase(head), act = lowercase(act);
  while (!name.empty() && name.back() == ' ') name.pop_back();
  auto& st = *scenes_;
  auto say = [&](const std::string& s) { return print(s), true; };
  if (head == "scenes") return showPanel("Scenes"), true;
  if (head != "scene") return false;
  if (act.empty()) return showPanel("Scenes"), true;
  // A name as it is written in the list, whatever its capitals.
  auto known = [&](const std::string& n) {
    for (auto& x : scenes::names(doc_))
      if (x == n) return x;
    for (auto& x : scenes::names(doc_))
      if (lowercase(x) == lowercase(n)) return x;
    return std::string();
  };
  try {
    if (act == "save" || act == "add") {
      const std::string n = name.empty() ? scenes::freeName(doc_) : name;
      const bool was = !known(n).empty();
      if (sceneSave(was ? known(n) : n)) print((was ? "Updated scene " : "Saved scene ") + n + " (it is kept in the file)");
      return true;
    }
    if (act == "list") {
      std::string all;
      for (auto& n : scenes::names(doc_)) all += (all.empty() ? "" : ", ") + n;
      return say(all.empty() ? "No scenes. Scene Save <name> keeps how the active view looks now." : "Scenes: " + all);
    }
    if (act == "stop") return st.playing = false, true;
    if (act == "next" || act == "previous" || act == "play") {
      if (scenes::names(doc_).empty()) return say("There are no scenes. Scene Save <name> keeps how the active view looks now.");
      if (act == "play") {
        if (st.playing) return st.playing = false, true;
        const std::string first = !name.empty() ? known(name) : !st.current.empty() && scenes::get(doc_, st.current) ? st.current : scenes::beside(doc_, "", 1, true);
        if (first.empty()) return say(name.empty() ? "No scene is set to show when they are played" : "There is no scene called " + name);
        st.playing = true;
        sceneGo(first);
        return say("Playing the scenes. Esc stops.");
      }
      const std::string to = scenes::beside(doc_, st.current, act == "next" ? 1 : -1);
      return sceneGo(to), st.reveal = true;
    }
    const bool one = act == "update" || act == "restore" || act == "delete" || act == "rename";
    if (!one) return say("Scene Save, Update, Restore, Next, Previous, Play, Rename, Delete or List");
    if (act == "rename") {   // the one chosen last
      if (st.current.empty() || !scenes::get(doc_, st.current)) return say("Choose a scene first");
      if (name.empty()) return say("Scene Rename <new name>");
      scenes::rename(doc_, st.current, name);
      return st.current = name, say("The scene is now called " + name);
    }
    const std::string n = name.empty() ? st.current : known(name);
    if (n.empty() || !scenes::get(doc_, n)) return say(name.empty() ? "Choose a scene first, or say which" : "There is no scene called " + name);
    if (act == "update") return sceneSave(n) ? say("Updated scene " + n) : true;
    if (act == "restore") return sceneGo(n), st.reveal = true;
    const std::string beside = scenes::beside(doc_, n, 1);
    scenes::remove(doc_, n);
    if (st.current == n) st.current = beside == n ? "" : beside;
    return say("Deleted scene " + n);
  } catch (const std::exception& e) {
    return say(e.what());
  }
}

// ---- the panel --------------------------------------------------------------------------------------

// A scene's own picture; for a named view that never had one, a picture of the model as it is now.
WGPUTextureView App::sceneShown(const scenes::Scene& s) {
  auto& st = *scenes_;
  auto& shown = st.pictures[s.name];
  if (!shown) shown = std::make_unique<ScenesState::Shown>();
  shown->picture.tidy();
  const std::string& of = s.picture.empty() ? s.camera : s.picture;
  if (shown->of == of || st.madeAt == ImGui::GetFrameCount()) return shown->picture.view();
  st.madeAt = ImGui::GetFrameCount();
  std::string file = s.picture;
  if (file.empty()) {
    render::Camera c;
    c.sceneRadius = std::max(doc_.boundingBox().valid() ? doc_.boundingBox().diagonal() / 2 : 1000.0, 1.0);
    if (!cameraFromText(s.camera, c)) return shown->of = of, nullptr;
    ViewPanel like;
    like.opt = views_[std::size_t(sceneView(false))].opt;
    render::DisplayOptions o = like.opt;
    o.shaded = true, o.rendered = o.xray = false;
    file = scenePicture(c, o);
  }
  shown->of = of;
  int w = 0, h = 0, n = 0;
  if (unsigned char* px = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(file.data()), int(file.size()), &w, &h, &n, 4)) {
    shown->picture.put(gpu_, std::vector<std::uint8_t>(px, px + std::size_t(w) * std::size_t(h) * 4), w, h);
    stbi_image_free(px);
  }
  return shown->picture.view();
}

void App::scenesPanel() {
  auto& st = *scenes_;
  const float u = uiPx(), h = ImGui::GetFrameHeight();
  const auto names = scenes::names(doc_);
  if (!st.current.empty() && std::find(names.begin(), names.end(), st.current) == names.end()) st.current.clear();
  for (auto it = st.pictures.begin(); it != st.pictures.end();) it = std::find(names.begin(), names.end(), it->first) == names.end() ? st.pictures.erase(it) : std::next(it);
  const int at = st.current.empty() ? -1 : int(std::find(names.begin(), names.end(), st.current) - names.begin());
  std::string todo;                           // done after the list is drawn

  // Drawn buttons, as in the Layers panel: the names show as tooltips.
  auto button = [&](const char* id, const char* tip, const std::function<void(ImDrawList*, ImVec2, float, ImU32)>& draw, bool enabled = true) {
    ImGui::BeginDisabled(!enabled);
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const bool hit = ImGui::Button((std::string("##") + id).c_str(), {h, h});
    draw(ImGui::GetWindowDrawList(), {a.x + h / 2, a.y + h / 2}, h * 0.30f, ImGui::GetColorU32(enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tip);
    ImGui::EndDisabled();
    ImGui::SameLine(0, 3 * u);
    return hit;
  };
  auto arrow = [](float dy) {
    return [dy](ImDrawList* d, ImVec2 c, float s, ImU32 k) { d->AddTriangleFilled({c.x, c.y + s * dy}, {c.x - s, c.y - s * 0.5f * dy}, {c.x + s, c.y - s * 0.5f * dy}, k); };
  };
  if (button("add", "New scene: keeps how the active view looks now", [](ImDrawList* d, ImVec2 c, float s, ImU32) {
        const ImU32 g = IM_COL32(70, 165, 80, 255);
        d->AddLine({c.x - s, c.y}, {c.x + s, c.y}, g, 2.2f), d->AddLine({c.x, c.y - s}, {c.x, c.y + s}, g, 2.2f);
      })) {
    const std::string n = scenes::freeName(doc_);
    if (sceneSave(n)) st.renaming = st.name = n, st.nameFocus = true;
  }
  if (button("update", "Update: the chosen scene becomes how the view looks now", [](ImDrawList* d, ImVec2 c, float s, ImU32 k) {
        d->PathArcTo(c, s * 0.95f, 0.5f, 5.4f, 20), d->PathStroke(k, 0, 1.7f);
        const ImVec2 p{c.x + s * 0.95f * std::cos(5.4f), c.y + s * 0.95f * std::sin(5.4f)};
        d->AddTriangleFilled({p.x - s * 0.55f, p.y + s * 0.25f}, {p.x + s * 0.5f, p.y + s * 0.5f}, {p.x + s * 0.3f, p.y - s * 0.6f}, k);
      }, at >= 0)) todo = "Scene Update " + st.current;
  if (button("delete", "Delete the chosen scene", [](ImDrawList* d, ImVec2 c, float s, ImU32) {
        const ImU32 r = IM_COL32(225, 85, 75, 255);
        d->AddLine({c.x - s, c.y - s}, {c.x + s, c.y + s}, r, 2), d->AddLine({c.x - s, c.y + s}, {c.x + s, c.y - s}, r, 2);
      }, at >= 0)) todo = "Scene Delete " + st.current;
  if (button("up", "Move up", arrow(-1), at > 0)) scenes::move(doc_, st.current, at - 1);
  if (button("down", "Move down", arrow(1), at >= 0 && at + 1 < int(names.size()))) scenes::move(doc_, st.current, at + 1);
  if (button("play", st.playing ? "Stop (Esc)" : "Play the scenes one after another", [&](ImDrawList* d, ImVec2 c, float s, ImU32 k) {
        if (st.playing) d->AddRectFilled({c.x - s * 0.8f, c.y - s * 0.8f}, {c.x + s * 0.8f, c.y + s * 0.8f}, k);
        else d->AddTriangleFilled({c.x - s * 0.7f, c.y - s}, {c.x - s * 0.7f, c.y + s}, {c.x + s, c.y}, k);
      }, st.playing || names.size() > 1)) todo = st.playing ? "Scene Stop" : "Scene Play";
  if (button("size", st.bigPictures ? "Names only" : "Show pictures", [&](ImDrawList* d, ImVec2 c, float s, ImU32 k) {
        for (int i = -1; i <= 1; ++i) {
          const float y = c.y + float(i) * s * 0.8f;
          if (!st.bigPictures) d->AddRectFilled({c.x - s, y - s * 0.28f}, {c.x - s * 0.3f, y + s * 0.28f}, k);
          d->AddLine({c.x + (st.bigPictures ? -s : 0), y}, {c.x + s, y}, k, 1.6f);
        }
      })) st.bigPictures = !st.bigPictures, savePrefs();
  if (st.details) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_TabSelected));
  const bool held = st.details;
  if (button("details", "What the chosen scene brings back, and how scenes follow one another", [](ImDrawList* d, ImVec2 c, float s, ImU32 k) {
        for (int i = -1; i <= 1; ++i) {   // three sliders
          const float y = c.y + float(i) * s * 0.8f, x = c.x + (i == 0 ? 0.45f : -0.35f) * s;
          d->AddLine({c.x - s, y}, {c.x + s, y}, k, 1.4f), d->AddCircleFilled({x, y}, s * 0.28f, k);
        }
      })) st.details = !st.details;
  if (held) ImGui::PopStyleColor();
  ImGui::NewLine();
  ImGui::Spacing();

  if (names.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Set up a view as you like it, then press + to keep it as a scene: the camera, what is hidden, the layers, the display mode and the sun. Click a scene to go back to it.");
    ImGui::PopStyleColor();
    return;
  }

  // ---- the scenes
  const float tall = st.bigPictures ? 56 * u : h, wide = tall * float(kWide) / float(kHigh);
  const float room = ImGui::GetContentRegionAvail().y, below = st.details ? std::max(ImGui::GetFrameHeightWithSpacing() * 2, room * 0.55f) : 0;
  ImGui::BeginChild("scenes", {0, std::max(tall * 1.5f, std::min(room - below, (tall + 6 * u) * float(names.size()) + 4 * u))});
  ImDrawList* dl = ImGui::GetWindowDrawList();
  int drop = -1;
  for (int i = 0; i < int(names.size()); ++i) {
    const auto s = scenes::get(doc_, names[std::size_t(i)]);
    if (!s) continue;
    ImGui::PushID(s->name.c_str());
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float full = ImGui::GetContentRegionAvail().x;
    const bool now = s->name == st.current, naming = st.renaming == s->name;
    if (naming) ImGui::SetNextItemAllowOverlap();
    if (ImGui::InvisibleButton("row", {full, tall + 4 * u}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight) && !naming && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) todo = "Scene Restore " + s->name;
    const bool hot = ImGui::IsItemHovered();
    if (now && st.reveal) ImGui::SetScrollHereY(), st.reveal = false;
    if (hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) st.renaming = st.name = s->name, st.nameFocus = true;
    if (ImGui::BeginDragDropSource()) {
      ImGui::SetDragDropPayload("scene", &i, sizeof i);
      ImGui::TextUnformatted(s->name.c_str());
      st.dragged = s->name;
      ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
      const bool after = ImGui::GetIO().MousePos.y > p.y + tall / 2;
      const float y = after ? p.y + tall + 5 * u : p.y - u;
      if (ImGui::AcceptDragDropPayload("scene", ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) dl->AddLine({p.x, y}, {p.x + full, y}, kOrange, 2 * u);
      if (ImGui::GetDragDropPayload() && ImGui::GetDragDropPayload()->IsDelivery()) drop = i + (after ? 1 : 0);
      ImGui::EndDragDropTarget();
    }
    const float lit = motion::ease(ImGui::GetID("lit"), now ? 1.f : hot ? 0.45f : 0.f);
    if (lit > 0.01f) dl->AddRectFilled(p, {p.x + full, p.y + tall + 4 * u}, ImGui::GetColorU32(ImGuiCol_TabSelected, lit), 5 * u);
    if (now) dl->AddRectFilled({p.x, p.y + 4 * u}, {p.x + 2.5f * u, p.y + tall}, kOrange, 1.5f * u);
    float x = p.x + 7 * u;
    if (st.bigPictures) {
      const ImVec2 a{x, p.y + 2 * u}, b{x + wide, p.y + 2 * u + tall};
      if (const auto view = ImGui::IsRectVisible(a, b) ? sceneShown(*s) : nullptr) dl->AddImageRounded(ImTextureRef(ImTextureID(view)), a, b, {0, 0}, {1, 1}, IM_COL32_WHITE, 4 * u);
      dl->AddRect(a, b, ImGui::GetColorU32(ImGuiCol_Border), 4 * u, 1.f);
      x = b.x + 8 * u;
    }
    if (naming) {
      ImGui::SetCursorScreenPos({x, p.y + 2 * u});
      ImGui::SetNextItemWidth(std::max(40 * u, p.x + full - x - 4 * u));
      if (st.nameFocus) ImGui::SetKeyboardFocusHere(), st.nameFocus = false;
      const bool done = ImGui::InputText("##name", &st.name, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
      if (done || ImGui::IsItemDeactivated()) {
        if (!ImGui::IsKeyPressed(ImGuiKey_Escape) && !st.name.empty() && st.name != s->name) {
          try {
            scenes::rename(doc_, s->name, st.name);
            if (st.current == s->name) st.current = st.name;
          } catch (const std::exception& e) {
            print(e.what());
          }
        }
        st.renaming.clear();
      }
    } else {
      const ImVec4 clip{x, p.y, p.x + full - 4 * u, p.y + tall + 4 * u};
      const float line = ImGui::GetTextLineHeight(), y = st.bigPictures ? p.y + tall / 2 + 2 * u - line * 1.05f : p.y + (tall + 4 * u - line) / 2;
      dl->AddText(nullptr, 0, {x, y}, ImGui::GetColorU32(ImGuiCol_Text), s->name.c_str(), nullptr, 0, &clip);
      if (st.bigPictures) {
        std::string say = !s->about.empty() ? s->about.substr(0, s->about.find('\n')) : s->keep == scenes::kCamera ? "View only" : s->keep & scenes::kLook ? s->look.mode : "";
        if (!s->play) say += say.empty() ? "Not played" : ", not played";
        dl->AddText(nullptr, 0, {x, y + line * 1.1f}, ImGui::GetColorU32(ImGuiCol_TextDisabled), say.c_str(), nullptr, 0, &clip);
      }
    }
    if (hot && !s->about.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", s->about.c_str());
    if (hot && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup("scene menu");
    if (ImGui::BeginPopup("scene menu")) {
      if (ImGui::MenuItem("Go to it")) todo = "Scene Restore " + s->name;
      if (ImGui::MenuItem("Update to how the view looks now")) todo = "Scene Update " + s->name;
      if (ImGui::MenuItem("Rename")) st.renaming = st.name = s->name, st.nameFocus = true;
      if (ImGui::MenuItem("Copy")) {
        scenes::Scene c = *s;
        for (int k = 2; k < 1000 && scenes::get(doc_, c.name); ++k) c.name = s->name + " (" + std::to_string(k) + ")";
        scenes::put(doc_, c, s->name), st.current = c.name;
      }
      ImGui::Separator();
      if (ImGui::MenuItem("Move up", nullptr, false, i > 0)) scenes::move(doc_, s->name, i - 1);
      if (ImGui::MenuItem("Move down", nullptr, false, i + 1 < int(names.size()))) scenes::move(doc_, s->name, i + 1);
      if (ImGui::MenuItem("Show when played", nullptr, s->play)) {
        scenes::Scene c = *s;
        c.play = !c.play;
        scenes::put(doc_, c);
      }
      ImGui::Separator();
      if (ImGui::MenuItem("Delete")) todo = "Scene Delete " + s->name;
      ImGui::EndPopup();
    }
    ImGui::SetCursorScreenPos({p.x, p.y + tall + 6 * u});
    ImGui::PopID();
  }
  ImGui::Dummy({1, 1});
  if (drop >= 0) {
    const int from = int(std::find(names.begin(), names.end(), st.dragged) - names.begin());
    if (from < int(names.size())) scenes::move(doc_, st.dragged, drop > from ? drop - 1 : drop);
  }
  ImGui::EndChild();

  if (!st.details) {
    if (!todo.empty()) sceneCommand(todo);
    return;
  }
  // ---- the chosen one, and how they follow one another
  if (const auto s = st.current.empty() ? std::nullopt : scenes::get(doc_, st.current)) {
    ImGui::SeparatorText("What it brings back");
    for (auto& k : scenes::keepNames()) {
      bool on = s->keep & k.what;
      if (ImGui::Checkbox(k.label, &on)) {
        scenes::Scene c = *s;
        if (c.layers.empty()) {   // a named view has only its camera: the rest is taken as it is now
          const std::string camera = c.camera, plane = c.plane, picture = c.picture;
          sceneTake(views_[std::size_t(sceneView(false))], c);
          c.camera = camera, c.picture = picture;
          if (!plane.empty()) c.plane = plane;
        }
        c.keep = on ? c.keep | k.what : c.keep & ~unsigned(k.what);
        scenes::put(doc_, c);
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", k.help);
    }
    if (st.aboutOf != s->name) st.aboutOf = s->name, st.about = s->about;
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##about", "Notes on this scene", &st.about);
    if (ImGui::IsItemDeactivatedAfterEdit() && st.about != s->about) {
      scenes::Scene c = *s;
      c.about = st.about;
      scenes::put(doc_, c);
    }
  }
  {
    ImGui::SeparatorText("From one to the next");
    scenes::Pace pace = scenes::pace(doc_);
    static scenes::Pace edited;
    static bool editing = false;
    if (!editing) edited = pace;
    float change = float(edited.change), wait = float(edited.wait);
    bool active = false, done = false;
    ImGui::SetNextItemWidth(90 * u);
    ImGui::SliderFloat("Seconds on the way", &change, 0, 5, change < 0.05f ? "at once" : "%.1f");
    active |= ImGui::IsItemActive(), done |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetNextItemWidth(90 * u);
    ImGui::SliderFloat("Seconds it stands", &wait, 0, 15, "%.1f");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("While the scenes are played");
    active |= ImGui::IsItemActive(), done |= ImGui::IsItemDeactivatedAfterEdit();
    edited.change = change < 0.05f ? 0 : change, edited.wait = wait;
    if (done) scenes::setPace(doc_, edited);
    editing = active;
  }
  if (!todo.empty()) sceneCommand(todo);
}

}  // namespace ak::app
