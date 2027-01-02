// The Tekla keys on the Structural screen: the chords, the plain letters, the box that takes
// numbers beside the pointer, and Quick Launch.
#include "ui.hpp"

#include "../chord.hpp"

#include <akriti/steel/commands.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/keys.hpp>
#include <akriti/steel/steel.hpp>

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace ak::app {

namespace {

// parseChord knows the letters and function keys; these are the rest of Tekla's.
Chord chordOf(const std::string& text) {
  Chord c = parseChord(text);
  if (c.key != ImGuiKey_None) return c;
  const std::size_t plus = text.rfind('+');
  const std::string last = plus == std::string::npos ? text : text.substr(plus + 1);
  if (last == "Space") c.key = ImGuiKey_Space;
  else if (last == "Enter") c.key = ImGuiKey_Enter;
  else if (last == "Left") c.key = ImGuiKey_LeftArrow;
  else if (last == "Right") c.key = ImGuiKey_RightArrow;
  else if (last == "Up") c.key = ImGuiKey_UpArrow;
  else if (last == "Down") c.key = ImGuiKey_DownArrow;
  return c;
}

bool letter(ImGuiKey k) { return k >= ImGuiKey_A && k <= ImGuiKey_Z; }
bool numberStart(unsigned c) { return (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '@' || c == '$' || c == '!'; }

std::vector<std::string> wordsOf(const std::string& line) {
  std::vector<std::string> out;
  std::string w;
  for (char c : line + " ") {
    if (c != ' ') w += c;
    else if (!w.empty()) out.push_back(w), w.clear();
  }
  return out;
}

std::string lowered(std::string s) {
  for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

void App::steelCommandClicked() { steelUi().typing = true; }

const Vec3* App::steelPivot() const {
  return persona_ == Persona::Structural && steel_ && steel_->pivot ? &*steel_->pivot : nullptr;
}

void App::steelHoldAxes(Vec3& point) const {
  if (persona_ != Persona::Structural || !steel_) return;
  const auto base = trackBase();
  if (!base) return;
  if (steel_->hold[0]) point.x = base->x;
  if (steel_->hold[1]) point.y = base->y;
  if (steel_->hold[2]) point.z = base->z;
}

bool App::steelKeyPress(bool otherBox, bool cmdFree) {
  ImGuiIO& io = ImGui::GetIO();
  SteelUi& ui = steelUi();
  const bool popup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  if (input_.empty() && !cmdActive_) ui.typing = false;
  // The box just answered, or the command line taking over from it, counts as a text box for a frame or two more: the next point's digits are not lost in it.
  if (ImGui::GetFrameCount() - ui.numberLeft <= 3) otherBox = false;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ui.typing = false;
  // The box beside the pointer and Quick Launch have the keys while they are up.
  if (ui.numberOpen || ui.quickOpen || ui.lengthOf != kNoObject) {
    // The box takes the keys a frame or two after it opens: what is typed meanwhile goes in by hand.
    if (ui.numberOpen && !ui.numberActive) {
      for (ImWchar c : io.InputQueueCharacters)
        if (c >= 32) appendUtf8(ui.number, c);
      io.InputQueueCharacters.resize(0);
    }
    focusInput_ = false;
    return true;
  }

  // With a drawing in front these would act on the model hidden behind it.
  if (ui.open >= 0 && !otherBox && !popup) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && input_.empty()) return ui.open = -1, true;
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && cmdFree) {
      print("A drawing is open: Esc goes back to the model. The drawing list deletes drawings.");
      return true;
    }
  }

  const bool running = session_.status() == CommandSession::Status::Collecting;
  const InputSpec* in = running ? session_.currentInput() : nullptr;
  const bool wantsPoint = in && in->kind == InputKind::Point && !session_.wantsOptionValue();
  // Letters are text when a box has them, or the prompt asks for words or a value.
  const bool words = otherBox || ui.typing || !input_.empty() || popup || asking_ ||
                     (running && (session_.wantsOptionValue() || (in && (in->kind == InputKind::Text || in->kind == InputKind::Number))));
  const bool letters = prefs_.steelLetters == 0 && !words;

  // Digits while a point is wanted open the box beside the pointer, already holding that digit.
  if (wantsPoint && !otherBox && !ui.typing && input_.empty() && !popup && !io.KeyCtrl && io.InputQueueCharacters.Size > 0 &&
      numberStart(io.InputQueueCharacters[0])) {
    ui.number.clear();
    for (ImWchar c : io.InputQueueCharacters) appendUtf8(ui.number, c);
    io.InputQueueCharacters.resize(0);
    ui.numberOpen = ui.numberFocus = true, ui.numberActive = false;
    ui.numberAt = io.MousePos;
    focusInput_ = false;
    return true;
  }

  // Letters go to the keys, not to the command line.
  if (letters && !io.KeyCtrl) {
    int kept = 0;
    for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
      const ImWchar c = io.InputQueueCharacters[i];
      if (c < 128 && std::isalpha(static_cast<int>(c))) continue;
      if (c == ' ' && io.KeyShift) continue;
      io.InputQueueCharacters[kept++] = c;
    }
    io.InputQueueCharacters.resize(kept);
  }
  if (popup) return false;

  auto taken = [&](const std::string& chord) {
    const Chord c = chordOf(chord);
    if (c.key == ImGuiKey_None || c.ctrl != io.KeyCtrl || c.shift != io.KeyShift || c.alt != io.KeyAlt) return false;
    const bool function = c.key >= ImGuiKey_F1 && c.key <= ImGuiKey_F12;
    if (otherBox && !function) return false;
    if (letter(c.key) && !c.ctrl && !c.alt && !letters) return false;
    // With text on the command line these keys edit it.
    const bool edits = c.key == ImGuiKey_Home || c.key == ImGuiKey_End || c.key == ImGuiKey_Tab ||
                       c.key == ImGuiKey_LeftArrow || c.key == ImGuiKey_RightArrow || c.key == ImGuiKey_UpArrow ||
                       c.key == ImGuiKey_DownArrow || (c.ctrl && !c.shift && !c.alt && (c.key == ImGuiKey_A || c.key == ImGuiKey_C));
    if (edits && (!cmdFree || ui.typing)) return false;
    // Tab holds the drawing direction while a point is wanted; arrows walk in WalkAbout.
    if (c.key == ImGuiKey_Tab && !c.ctrl && wantsPoint) return false;
    const bool arrow = c.key >= ImGuiKey_LeftArrow && c.key <= ImGuiKey_DownArrow;
    if (arrow && walking_) return false;
    return ImGui::IsKeyPressed(c.key, arrow);
  };
  auto run = [&](const std::string& command, const std::string& message) {
    shortcutTaken_ = io.KeyCtrl;
    io.InputQueueCharacters.resize(0);
    if (command.empty()) print(message);
    else if (!steelKeyCommand(command)) runShortcut(command);
  };
  // Keys the person has set themselves stay theirs.
  for (const steel::Key& k : steel::keys())
    if (!keyOverrides_.count(k.chord) && taken(k.chord)) {
      run(k.command, k.message);
      return true;
    }
  // A letter with nothing on it says so, so that it doesn't look as if the key was lost.
  if (letters && !io.KeyCtrl && !io.KeyAlt)
    for (int k = ImGuiKey_A; k <= ImGuiKey_Z; ++k)
      if (ImGui::IsKeyPressed(ImGuiKey(k), false)) {
        const std::string chord = std::string(io.KeyShift ? "Shift+" : "") + char('A' + (k - ImGuiKey_A));
        if (keyOverrides_.count(chord)) return false;
        print(chord + " has no command here. Ctrl+Q searches them; Options > Keys lists the keys.");
        return true;
      }
  return false;
}

namespace {
// Properties go only between pieces of one kind; a plate's profile is no beam's.
const char* copyKind(const steel::Entity& e) {
  if (const auto* p = e.as<steel::PartData>()) return p->form == steel::PartData::PlateForm ? "plate" : "beam";
  return e.as<steel::BoltData>() ? "bolt" : e.as<steel::WeldData>() ? "weld" : e.as<steel::GridData>() ? "grid" : "line";
}
}  // namespace

bool App::steelKeyCommand(const std::string& line) {
  // A command that cannot be done says why; it must never end the program.
  try {
    return steelKeyRun(line);
  } catch (const std::exception& e) {
    print(e.what());
    return true;
  }
}

bool App::steelKeyRun(const std::string& line) {
  if (persona_ != Persona::Structural) return false;
  const std::vector<std::string> a = wordsOf(line);
  if (a.empty()) return false;
  const std::string head = lowered(a[0]), arg = a.size() > 1 ? lowered(a[1]) : "";
  if (head.rfind("steel", 0) != 0) return false;
  SteelUi& ui = steelUi();
  ViewPanel& v = views_[activeView_];
  auto onOff = [&](bool& on, const char* what) {
    on = !on;
    print(std::string(what) + (on ? " on" : " off"));
  };
  auto pickedParts = [&] {
    std::vector<ObjectId> out;
    for (ObjectId id : doc_.selection())
      if (steel::entityOf(doc_, id)) out.push_back(id);
    return out;
  };

  if (head == "steelquicklaunch") ui.quickOpen = ui.quickFocus = true, ui.quick.clear(), focusInput_ = false;
  else if (head == "steeldirect") onOff(ui.direct, "Direct modification");
  else if (head == "steeltoolbar") onOff(ui.toolbar, "Contextual toolbar"), ui.barHidden = false;
  else if (head == "steelsmartselect") onOff(ui.smart, "Smart select");
  else if (head == "steelhighlight") onOff(ui.highlight, "Highlight under the pointer");
  else if (head == "steelselect") {
    const auto level = ui.pick.level;
    ui.pick = steel::Switches{};
    ui.pick.level = level;
    if (arg == "parts") ui.pick.joints = ui.pick.bolts = ui.pick.welds = ui.pick.grids = ui.pick.lines = ui.pick.other = false;
    print(arg == "parts" ? "Selection switches: parts only (F2 for all)" : "All selection switches on");
    savePrefs();
  } else if (head == "steelsnap") {
    auto flip = [&](std::initializer_list<bool SnapSettings::*> flags, const char* what) {
      const bool on = !(snaps_.**flags.begin());
      for (auto f : flags) snaps_.*f = on;
      print(std::string("Snap to ") + what + (on ? " on" : " off"));
    };
    if (arg == "reference") flip({&SnapSettings::end, &SnapSettings::point, &SnapSettings::intersection}, "reference points");
    else if (arg == "geometry") flip({&SnapSettings::mid, &SnapSettings::center, &SnapSettings::vertex}, "geometry points");
    else if (arg == "nearest") flip({&SnapSettings::near}, "the nearest point");
    else {
      snaps_.osnap = !snaps_.osnap;
      print(snaps_.osnap ? "Snapping on" : "Any position: snapping off (F7 again turns it on)");
    }
  } else if (head == "steelhold") {
    const int i = arg == "y" ? 1 : arg == "z" ? 2 : 0;
    ui.hold[i] = !ui.hold[i];
    print(std::string(1, char('X' + i)) + (ui.hold[i] ? " held at the last point's value" : " free again"));
  } else if (head == "steeltyped") {
    ui.typedMode = arg == "relative" ? 'r' : arg == "global" ? 'w' : 0;
    print(ui.typedMode == 'r' ? "Typed x,y,z are from the last point" : ui.typedMode == 'w' ? "Typed x,y,z are in the model" : "Typed x,y,z are on the work plane");
  } else if (head == "steelzoom") {
    if (!v.locked) saveView(v), v.cam.zoom(arg == "in" ? 1 / prefs_.zoomFactor : prefs_.zoomFactor);
  } else if (head == "steelpan" && a.size() < 3) {
    // P: drags with the left button slide the view until Esc.
    if (session_.status() == CommandSession::Status::Collecting) print("While a command runs, drag with the middle button to move the view");
    else if (!v.locked && windowCommand("Pan", true)) print("Drag to move the view. Esc ends it");
  } else if (head == "steelpan") {
    if (!v.locked && a.size() > 2) {
      const double step = std::max(1.f, v.size.y) * prefs_.panStep / 100;
      v.cam.pan(std::atof(a[1].c_str()) * step, std::atof(a[2].c_str()) * step, std::max(1.f, v.size.y));
    }
  } else if (head == "steelturn") {
    if (!v.locked && a.size() > 2)   // orbit() takes pixels of 0.4 degrees
      saveView(v), orbitView(v, std::atof(a[1].c_str()) / 0.4, std::atof(a[2].c_str()) / 0.4);
  } else if (head == "steelcentre") {
    if (hoverValid_ && !v.locked) saveView(v), v.cam.target = hoverSnap_.point;
  } else if (head == "steelviewpoint") {
    if (hoverValid_) ui.pivot = hoverSnap_.point, print("The view now turns about this point");
    else ui.pivot.reset(), print("Point at what the view should turn about, then press V");
  } else if (head == "steelplanview") {
    const bool plan = v.cam.kind == render::ViewKind::Top;
    runShortcut(plan ? "SetView Perspective" : "SetView Top");
  } else if (head == "steelinquire") {
    const auto ids = pickedParts();
    if (ids.empty()) print("Pick something first");
    double weight = 0;
    for (ObjectId id : ids) {
      const steel::Entity& e = *steel::entityOf(doc_, id);
      std::string text = doc_.get(id)->name;
      for (auto& [key, value] : steel::properties(e))
        if (key == "profile" || key == "material" || key == "class" || key == "size" || key == "standard") text += "  " + value;
      if (e.as<steel::PartData>()) {
        char b[64];
        std::snprintf(b, sizeof b, "  %.0f mm  %.1f kg", steel::cutLength(e), steel::weightOf(e));
        text += b;
        weight += steel::weightOf(e);
      }
      print(text);
    }
    if (ids.size() > 1 && weight > 0) {
      char b[64];
      std::snprintf(b, sizeof b, "%zu picked, %.1f kg in all", ids.size(), weight);
      print(b);
    }
  } else if (head == "steelcopyproperties") {
    const auto ids = pickedParts();
    if (ids.size() != 1) return print("Pick one piece to copy from"), true;
    const steel::Entity& e = *steel::entityOf(doc_, ids[0]);
    if (const auto* j = e.as<steel::JointData>()) {
      ui.copied.assign(j->values.begin(), j->values.end());
      std::erase_if(ui.copied, [](auto& kv) { return kv.first == "omit"; });
      ui.copiedKind = "joint " + std::to_string(j->number);
    } else {
      ui.copied = steel::properties(e);
      std::erase_if(ui.copied, [](auto& kv) { return kv.first == "start" || kv.first == "end"; });
      ui.copiedKind = copyKind(e);
    }
    print("Properties copied. Pick other pieces and press Shift+V");
  } else if (head == "steelpasteproperties") {
    if (ui.copiedKind.empty()) return print("Copy a piece's properties first (Shift+C)"), true;
    int done = 0;
    Transaction tx(doc_, "Paste properties");
    for (ObjectId id : pickedParts()) {
      steel::Entity e = *steel::entityOf(doc_, id);
      if (auto* j = e.as<steel::JointData>()) {
        if (ui.copiedKind != "joint " + std::to_string(j->number)) continue;
        const auto omit = j->values.find("omit");
        const std::string kept = omit == j->values.end() ? "" : omit->second;
        j->values.clear();
        j->values.insert(ui.copied.begin(), ui.copied.end());
        if (!kept.empty()) j->values["omit"] = kept;
      } else {
        if (e.owner != kNoObject) continue;
        if (ui.copiedKind != copyKind(e)) continue;
        for (auto& [key, value] : ui.copied) steel::setProperty(e, key, value);
      }
      if (!(e == *steel::entityOf(doc_, id))) steel::update(doc_, id, e);
      ++done;
    }
    print(done ? std::to_string(done) + " changed" : "Nothing picked that these properties fit");
  } else if (head == "steelshift") {
    const std::string key = arg == "onplane" ? "onPlane" : arg == "depth" ? "depth" : "rotation";
    const std::vector<std::string> steps = key == "onPlane" ? std::vector<std::string>{"Left", "Middle", "Right"}
                                           : key == "depth" ? std::vector<std::string>{"Behind", "Middle", "Front"}
                                                            : std::vector<std::string>{"Front", "Top", "Back", "Below"};
    const int by = a.size() > 2 ? std::atoi(a[2].c_str()) : 1;
    const bool round = key == "rotation" || (a.size() > 3 && lowered(a[3]) == "wrap");
    Transaction tx(doc_, "Position");
    int done = 0;
    for (ObjectId id : pickedParts()) {
      steel::Entity e = *steel::entityOf(doc_, id);
      if (!e.as<steel::PartData>() || e.owner != kNoObject) continue;
      for (auto& [k, value] : steel::properties(e)) {
        if (k != key) continue;
        const int n = int(steps.size());
        int at = int(std::find(steps.begin(), steps.end(), value) - steps.begin()) % n;
        at = round ? (at + by + n) % n : std::clamp(at + by, 0, n - 1);
        if (steps[std::size_t(at)] != value && steel::setProperty(e, key, steps[std::size_t(at)])) {
          steel::update(doc_, id, e);
          print(doc_.get(id)->name + ": " + (key == "onPlane" ? "on plane " : key == "depth" ? "at depth " : "rotation ") + steps[std::size_t(at)]);
          ++done;
        }
        break;
      }
    }
    if (!done) print("Pick parts first; they can go no further this way");
  } else if (head == "steelprintdrawing") {
    if (ui.open < 0) return print("Open a drawing first (Ctrl+L lists them)"), true;
    runCommandLine("SteelExportDrawings Format=pdf Drawings=" + std::to_string(ui.open) + " Drawings");
  } else if (head == "steelnextdrawing") {
    const steel::Project pr = steel::project(doc_);
    if (pr.drawings.empty()) return print("No drawings yet"), true;
    const auto n = std::ptrdiff_t(pr.drawings.size());
    auto at = std::find_if(pr.drawings.begin(), pr.drawings.end(), [&](auto& d) { return d.id == ui.open; }) - pr.drawings.begin();
    const int by = a.size() > 1 ? std::atoi(a[1].c_str()) : 1;
    at = at == n ? (by > 0 ? 0 : n - 1) : (at + by + n) % n;
    ui.open = pr.drawings[std::size_t(at)].id, ui.zoom = 1, ui.pan = {0, 0};
  } else if (head == "steelpropertiesdialog") {
    if (!steelOpenDialog(0)) windowCommand("Properties", false);
  } else if (head == "steeljointdialog") {
    if (!steelOpenDialog(a.size() > 1 ? std::atoi(a[1].c_str()) : 0)) print("Pick a component, or name its number");
    else if (a.size() > 2) ui.dialog.wantTab = a[2];
  } else
    return false;
  return true;
}

void App::steelFrame() {
  if (persona_ != Persona::Structural) return;
  SteelUi& ui = steelUi();
  // A drawing takes the place of the views: what was picked or running there ends. A command begun
  // while it is up needs the views to pick in, so the drawing makes way.
  if (ui.openWas < 0 && ui.open >= 0) {
    if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
    ui.stayName.clear();
    doc_.clearSelection();
  } else if (ui.open >= 0 && session_.status() == CommandSession::Status::Collecting) {
    if (const InputSpec* in = session_.currentInput(); in && (in->kind == InputKind::Point || in->kind == InputKind::Objects)) ui.open = -1;
  }
  ui.openWas = ui.open;
  if (ui.lineAxis >= 0 && ui.linePlane && ui.lineView < int(views_.size()) && views_[ui.lineView].cam.kind != ui.lineKind) {
    auto& own = views_[ui.lineView].cam.customCPlane;
    if (own && (own->origin - ui.linePlane->origin).length() < 1e-9 && (own->normal() - ui.linePlane->normal()).length() < 1e-9) own.reset();
    ui.lineAxis = -1, ui.linePlane.reset();
  }
  if (const std::string dir = steelFolder(); dir != ui.outputFolder) ui.outputFolder = dir, steel::setOutputFolder(dir);
  steelLengthBox();
  steelDialog();
  steelNumberingDialog();
  steelReportWindow();
  steelContextToolbar();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float u = uiPx();

  if (ui.numberOpen) {
    const bool wanted = session_.status() == CommandSession::Status::Collecting && session_.currentInput() &&
                        session_.currentInput()->kind == InputKind::Point;
    ImGui::SetNextWindowPos({ui.numberAt.x + 18 * u, ui.numberAt.y + 18 * u});
    ImGui::Begin("##steelnumber", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextUnformatted(ui.typedMode == 'r' ? "From the last point" : ui.typedMode == 'w' ? "In the model" : "Distance, or x,y,z");
    ImGui::SetNextItemWidth(190 * u);
    const bool fresh = ui.numberFocus;
    if (fresh) ImGui::SetKeyboardFocusHere(), ui.numberFocus = false;
    // The digit that opened the box is already in it: the cursor goes after it, nothing selected.
    auto toEnd = [](ImGuiInputTextCallbackData* d) {
      auto* first = static_cast<int*>(d->UserData);
      if (*first > 0) d->CursorPos = d->SelectionStart = d->SelectionEnd = d->BufTextLen, --*first;
      return 0;
    };
    static int settle = 0;
    if (fresh) settle = 2;
    const bool enter = ImGui::InputText("##value", &ui.number,
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackAlways, toEnd, &settle);
    ui.numberActive = ImGui::IsItemActive();
    const bool gone = !fresh && !ImGui::IsItemActive() && !enter && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    ImGui::End();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || !wanted || gone) {
      ui.numberOpen = false;
    } else if (enter) {
      ui.numberOpen = false, ui.numberLeft = ImGui::GetFrameCount();
      std::string text = steel::typedPoint(ui.number);
      // Tekla's work plane stays where it is whatever the view looks at: x,y,z typed in an elevation are
      // the model's, unless the person has set a plane of their own. ($ always means the view's plane.)
      const auto& own = views_[activeView_].cam.customCPlane;
      const bool viewsOnly = !own || (ui.linePlane && ui.lineAxis >= 0 && ui.lineView == activeView_ && (own->origin - ui.linePlane->origin).length() < 1e-9);
      if (!ui.typedMode && viewsOnly && text == ui.number && std::count(text.begin(), text.end(), ',') == 2) text = "w" + text;
      if (ui.typedMode && text.find(',') != std::string::npos && !text.empty() && (std::isdigit(static_cast<unsigned char>(text[0])) || text[0] == '-'))
        text = ui.typedMode + text;
      if (!text.empty()) {
        input_ = text;
        submitInput();
        // One number: that far from the last point, towards the pointer.
        if (const auto base = trackBase(); aids_.distance && base && hoverValid_) {
          const Vec3 way = hoverSnap_.point - *base;
          if (way.length() > 1e-9) {
            const Vec3 at = *base + way.normalized() * *aids_.distance;
            aids_.clearOnce();
            session_.feedPoint(at);
          }
        }
      }
    }
  }

  if (ui.quickOpen) {
    const float w = 420 * u;
    ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x - w - 12 * u, vp->WorkPos.y + 70 * u});
    ImGui::SetNextWindowSize({w, 0});
    ImGui::Begin("Quick Launch", &ui.quickOpen, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool fresh = ui.quickFocus;
    if (fresh) ImGui::SetKeyboardFocusHere(), ui.quickFocus = false;
    const bool enter = ImGui::InputTextWithHint("##find", "a command, a component (144, base plate) or a drawing", &ui.quick,
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    struct Hit {
      std::string label, line;
      bool starts;
    };
    std::vector<Hit> hits;
    if (!ui.quick.empty()) {
      const std::string find = lowered(ui.quick);
      const steel::Project pr = steel::project(doc_);
      for (const auto& d : pr.drawings)
        if (lowered(d.mark + " " + d.name).find(find) != std::string::npos)
          hits.push_back({"Drawing  " + d.mark + "  " + d.name, "SteelOpenDrawing " + std::to_string(d.id), lowered(d.mark) == find});
      for (const steel::ComponentDef* c : steel::findComponents(ui.quick))
        hits.push_back({"Component  " + std::to_string(c->number) + "  " + c->name,
                        std::string(c->detail ? "SteelDetail " : "SteelConnect ") + std::to_string(c->number),
                        std::to_string(c->number) == find});
      for (const std::string& name : completeCommand(ui.quick))
        hits.push_back({name, name, lowered(name).rfind(find, 0) == 0});
      std::stable_partition(hits.begin(), hits.end(), [](const Hit& h) { return h.starts; });
    }
    if (hits.size() > 12) hits.resize(12);
    std::string chosen = enter && !hits.empty() ? hits.front().line : "";
    for (std::size_t i = 0; i < hits.size(); ++i)
      if (ImGui::Selectable(hits[i].label.c_str(), i == 0)) chosen = hits[i].line;
    if (hits.empty() && !ui.quick.empty()) ImGui::TextDisabled("Nothing by that name");
    const bool away = !fresh && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsMouseClicked(0);
    ImGui::End();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || away) ui.quickOpen = false;
    if (!chosen.empty()) {
      ui.quickOpen = false;
      if (chosen.rfind("SteelConnect ", 0) == 0 || chosen.rfind("SteelDetail ", 0) == 0) startCommand(chosen);
      else runShortcut(chosen);
    }
  }
}

}  // namespace ak::app
