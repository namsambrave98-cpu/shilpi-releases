// The Structural screen's own panels: the properties of steel objects (with their marks and a
// component's settings), the list of components, the drawing list, and a drawing shown in place of
// the views.
#include "app.hpp"

#include "icons3d.hpp"
#include "prop_rows.hpp"
#include "properties_panel.hpp"
#include "steel/ui.hpp"

#include <akriti/units.hpp>
#include <akriti/parts/section.hpp>
#include <akriti/steel/commands.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/drawing.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/steel.hpp>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <filesystem>
#include <set>

namespace ak::app {

App::SteelUi& App::steelUi() {
  if (!steel_) steel_ = std::make_shared<SteelUi>();
  return *steel_;
}

namespace {

const char* const kTypes[] = {"All", "Single part", "Assembly", "Connection", "General arrangement"};
const char kLetters[] = {0, 'W', 'A', 'J', 'G'};

// A property's name as Tekla writes it in its property pane.
std::string nameOf(const std::string& key) {
  static const std::map<std::string, std::string> m = {
      {"name", "Name"}, {"profile", "Profile"}, {"material", "Material"}, {"finish", "Finish"}, {"class", "Class"},
      {"partPrefix", "Part prefix"}, {"partStart", "Part start no."}, {"assemblyPrefix", "Assembly prefix"},
      {"assemblyStart", "Assembly start no."}, {"onPlane", "On plane"}, {"onPlaneOffset", "On plane offset"},
      {"rotation", "Rotation"}, {"rotationOffset", "Rotation angle"}, {"depth", "At depth"}, {"depthOffset", "Depth offset"},
      {"startOffset", "Start offset"}, {"endOffset", "End offset"}, {"start", "Start point"}, {"end", "End point"},
      {"type", "Type"}, {"camber", "Camber"}, {"size", "Bolt size"}, {"standard", "Bolt standard"}, {"x", "Spacing X"},
      {"y", "Spacing Y"}, {"tolerance", "Hole tolerance"}, {"cutLength", "Cut length"}, {"extraLength", "Extra length"},
      {"slotX", "Slot X"}, {"slotY", "Slot Y"}, {"washer1", "Washer at head"}, {"washer2", "Second washer"}, {"nut1", "Nut"},
      {"nut2", "Second nut"}, {"z", "Levels Z"}, {"labelsX", "Labels X"}, {"labelsY", "Labels Y"}, {"labelsZ", "Labels Z"},
      {"phase", "Phase"}, {"above", "Size above line"}, {"below", "Size below line"}, {"site", "Site weld"}, {"around", "All round"},
      {"top", "Top level"}, {"bottom", "Bottom level"}, {"startDx", "First bolt at"}, {"shape", "Shape"}, {"count", "Bolts in circle"},
      {"diameter", "Circle diameter"}, {"slotIn", "Slots in part no."}, {"holesOnly", "Holes only"}};
  const auto it = m.find(key);
  return it == m.end() ? key : it->second;
}

std::vector<std::string> choicesOf(const std::string& key, const steel::Entity& of) {
  if (key == "onPlane") return {"Middle", "Left", "Right"};
  if (key == "rotation") return {"Front", "Top", "Back", "Below"};
  if (key == "depth") return {"Middle", "Front", "Behind"};
  if (key == "type" && of.as<steel::BoltData>()) return {"site", "workshop"};
  if (key == "type" && of.as<steel::WeldData>()) {
    std::vector<std::string> out;
    for (int t : steel::weldTypes()) out.push_back(steel::weldTypeName(t));
    return out;
  }
  if (of.as<steel::WeldData>() && (key == "site" || key == "around")) return {"yes", "no"};
  if (key == "material") return steel::materialNames();
  if (key.rfind("washer", 0) == 0 || key.rfind("nut", 0) == 0) return {"yes", "no"};
  return {};
}

}  // namespace

// Where files go that are named without a folder: beside the model, as Tekla writes into the model's
// folder. Never the folder the program was started in, which nobody finds again.
std::string App::steelFolder() const {
  // A folder the person chose (SetWorkingFolder) goes before it.
  std::error_code bad;
  static const std::filesystem::path began = std::filesystem::current_path(bad);
  if (const auto now = std::filesystem::current_path(bad); !bad && now != began) return now.generic_string();
  std::filesystem::path dir = currentPath_.empty() ? std::filesystem::path() : std::filesystem::path(currentPath_).parent_path();
  if (dir.empty()) {
    const char* home = std::getenv("USERPROFILE");
    if (!home) home = std::getenv("HOME");
    dir = home ? std::filesystem::path(home) : std::filesystem::current_path();
  }
  return dir.generic_string();
}

bool App::steelConnecting(const std::string& button) const {
  const CommandDef* c = session_.status() == CommandSession::Status::Collecting ? session_.command() : nullptr;
  if (!c || (c->name != "SteelConnect" && c->name != "SteelDetail")) return false;
  const std::string running = steel_ && steel_->connectLine.rfind(c->name, 0) == 0 ? steel_->connectLine : c->name;
  return button == running;
}

bool App::steelCommand(const std::string& line) {
  if (persona_ != Persona::Structural) return false;
  const std::string head = line.substr(0, line.find(' '));
  std::string low = head;
  for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
  if (low == "steelopendrawing") {
    SteelUi& ui = steelUi();
    ui.open = line.size() > head.size() ? std::atoi(line.c_str() + head.size()) : -1;
    ui.zoom = 1, ui.pan = {0, 0};
    return true;
  }
  if (steelKeyCommand(line)) return true;
  if (low == "steelconnect" || low == "steeldetail") {
    // Shift and a component's button opens its dialog. What was set there with nothing picked
    // goes into the next ones made.
    const int number = line.size() > head.size() ? std::atoi(line.c_str() + head.size()) : 0;
    if (number && line.find_first_not_of("0123456789", head.size() + 1) == std::string::npos) {
      if (ImGui::GetIO().KeyShift) return steelOpenDialog(number);
      steelUi().connectLine = lastRun_ = head + " " + std::to_string(number);   // Enter and Repeat bring back this one
      const auto it = steelUi().nextValues.find(number);
      if (it != steelUi().nextValues.end() && !it->second.empty()) {
        std::string set;
        for (const auto& [key, value] : it->second)
          if (value.find_first_of(";\"") == std::string::npos) set += (set.empty() ? "" : ";") + key + ":" + value;
          else print("Left out for this one: " + key + " = " + value);
        if (!set.empty()) {
          startCommand(line + " \"Set=" + set + "\"");
          return true;
        }
      }
    } else if (!number) {
      steelUi().connectLine = head;
    }
  }
  if (low == "move" && line == head && steelMovePicked()) return true;
  if (low == "copy" && line == head)
    for (ObjectId id : doc_.selection())
      if (const steel::Entity* e = steel::entityOf(doc_, id))
        if (const auto* j = e->as<steel::JointData>();
            j && !std::all_of(j->inputs.begin(), j->inputs.end(), [&](ObjectId i) { return doc_.selection().count(i) > 0; })) {
          print("A component is copied only with its members: pick them too");
          break;
        }
  if (line != head) return false;
  if (low == "numberingsettings") return steelOpenNumbering(), true;
  // Lists open in a window: the command line has room for their last line only.
  if (low == "steelreport" || low == "report" || low == "numberpreview") {
    SteelUi& ui = steelUi();
    ui.reportKind = low == "numberpreview" ? "preview" : ui.reportKind.empty() || ui.reportKind == "preview" ? "assembly" : ui.reportKind;
    ui.reportAt = 0, ui.reportFocus = true;
    return true;
  }
  if (low == "exportifc") {   // beside the model, under its name
    const std::string name = currentPath_.empty() ? "model" : std::filesystem::path(currentPath_).stem().string();
    runCommandLine("ExportIFC \"" + (std::filesystem::path(steelFolder()) / (name + ".ifc")).generic_string() + "\"");
    return true;
  }
  if (low == "steeldrawings" || low == "drawinglist" || low == "documentmanager") return showPanel("Drawings"), true;
  if (low == "steelcomponents") return showPanel("Components"), true;
  return false;
}

// ---- habits of the Tekla screen ---------------------------------------------------------------

// A command that makes a piece starts again after each one, with the same settings, until Esc
// (or Enter before anything is picked).
void App::steelStayOn() {
  if (persona_ != Persona::Structural) return;
  static const std::set<std::string> kStays{"SteelColumn", "SteelBeam",    "SteelBrace",   "SteelPolyBeam", "SteelPlate",
                                            "SteelBolt",   "SteelWeld",    "SteelConnect", "SteelDetail"};
  const CommandDef* c = session_.command();
  // A column stands as soon as its place is clicked. Two sided connections and Combine have all they
  // need at the last piece picked. None of them waits for Enter.
  if (c && session_.status() == CommandSession::Status::Collecting && !session_.wantsOptionValue()) {
    const InputSpec* in = session_.currentInput();
    if (in && ((c->name == "SteelColumn" && !session_.pendingPoints().empty()) ||
               (c->group == "Steel" && in->kind == InputKind::Objects && in->maxCount > 1 && int(session_.pendingObjects().size()) >= in->maxCount)))
      session_.enter();
  }
  // A click back on the first corner closes a plate or a cut, as in Tekla; that click is no corner.
  if (c && (c->name == "SteelPlate" || c->name == "SteelPolygonCut") && session_.status() == CommandSession::Status::Collecting)
    if (const auto& at = session_.pendingPoints(); at.size() > 3 && (at.back() - at.front()).length() < 1e-6 && session_.takeBack()) session_.enter();
  // A new grid is brought into view, as a new model's first view is.
  if (c && c->name == "SteelGrid") {
    SteelUi& ui = steelUi();
    if (session_.status() == CommandSession::Status::Collecting) ui.gridAsked = true;
    else if (ui.gridAsked && session_.status() == CommandSession::Status::Done) ui.gridAsked = false, runShortcut("Zoom All Extents");
  }
  if (!c || !kStays.count(c->name)) {
    if (steel_) steel_->stayName.clear();
    return;
  }
  SteelUi& ui = steelUi();
  if (session_.status() == CommandSession::Status::Collecting) {
    if (ui.stayName != c->name) ui.stayName = c->name, ui.stayMark = doc_.objectCount();
  } else if (!ui.stayName.empty()) {
    const bool made = session_.status() == CommandSession::Status::Done && ui.stayName == c->name && doc_.objectCount() > ui.stayMark;
    ui.stayName.clear();
    if (!made) return;
    if (c->name != "SteelConnect" && c->name != "SteelDetail") return repeatLast();
    // A component comes back with its number, so the next pick is the next pair of parts.
    int number = 0;
    ObjectId newest = kNoObject;
    for (ObjectId id : steel::steelObjects(doc_))
      if (const auto* e = steel::entityOf(doc_, id))
        if (const auto* j = e->as<steel::JointData>(); j && id > newest) newest = id, number = j->number;
    if (number) runCommandLine(c->name + " " + std::to_string(number));
  }
}

// ---- properties -------------------------------------------------------------------------------

std::size_t App::steelHandleCount() const { return steel_ ? steel_->grips.size() : 0; }

// A command that makes something is waiting: the pane then shows what it will make.
bool App::steelCreating() const {
  if (persona_ != Persona::Structural || session_.status() != CommandSession::Status::Collecting) return false;
  static const std::set<std::string> kMakes{"SteelColumn", "SteelBeam", "SteelBrace", "SteelPolyBeam",
                                            "SteelPlate",  "SteelBolt", "SteelWeld",  "SteelGrid"};
  const CommandDef* c = session_.command();
  return c && kMakes.count(c->name) && !session_.options().empty();
}

// The library of profiles as a list to search; true when one was chosen. Names it has no row for
// (PL10*200) are typed and taken with Enter.
static bool profileList(std::string& filter, const std::string& shown, std::string& chosen) {
  if (!ImGui::BeginCombo("##profile", shown.c_str(), ImGuiComboFlags_HeightLargest)) return false;
  if (ImGui::IsWindowAppearing()) filter.clear(), ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(-FLT_MIN);
  const bool enter = ImGui::InputTextWithHint("##find", "search or type: ISMB300, IPE200, PL10*200", &filter, ImGuiInputTextFlags_EnterReturnsTrue);
  const std::vector<std::string> found = parts::Catalogue::instance().search(filter, 300);
  if (enter) {
    if (steel::sectionFor(filter)) chosen = filter;
    else if (!found.empty()) chosen = found.front();   // the one on top, as the list shows it
    if (!chosen.empty()) ImGui::CloseCurrentPopup();
  }
  for (const std::string& name : found)
    if (ImGui::Selectable(name.c_str(), name == shown)) chosen = name;
  if (found.empty()) ImGui::TextDisabled("No profile by that name");
  ImGui::EndCombo();
  return !chosen.empty();
}

// The footer of Tekla's property pane: nothing typed there touches the model until Modify.
bool PropertiesUi::modifyBar(bool waiting) {
  App::SteelUi& ui = a_.steelUi();
  const float u = props::px();
  // Enabled also while a box still holds what was just typed: the click on Modify leaves the box.
  ImGui::BeginDisabled(!waiting && !(typing_.id && typing_.now != typing_.was));
  const bool apply = ImGui::Button("Modify", {90 * u, 0});
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Put what was changed here on what is picked");
  ImGui::SameLine();
  if (ImGui::Button("Reset")) ui.pending.clear(), typing_ = {};
  ImGui::EndDisabled();
  return apply && !ui.pending.empty();
}

void PropertiesUi::steelPage(const Picked& p) {
  App::SteelUi& ui = a_.steelUi();
  if (a_.steelCreating()) {
    ImGui::TextWrapped("%s", a_.promptText().c_str());
    if (props::section("Defaults for the next one"))
      for (OptionSpec o : a_.session_.options()) {
        std::string key = o.name;
        key[0] = char(std::tolower(static_cast<unsigned char>(key[0])));
        if (const std::string said = nameOf(key); said != key) o.label = said;   // the pane's own words
        if (key == "size" && a_.session_.command()->name == "SteelWeld") o.label = nameOf("above");
        // A member's profile from the library, as for one that is picked; plates take a thickness.
        if (o.name == "Profile" && a_.session_.command()->name != "SteelPlate") {
          ImGui::AlignTextToFramePadding();
          ImGui::TextUnformatted("Profile");
          ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.45f);
          ImGui::SetNextItemWidth(-1);
          std::string chosen;
          if (profileList(ui.profileFilter, o.value, chosen)) {
            a_.session_.setOption("Profile", chosen);
            break;
          }
          continue;
        }
        if (a_.optionWidget(o, ImGui::GetContentRegionAvail().x)) break;   // the list may have changed
      }
    return;
  }
  std::vector<const steel::Entity*> picked;
  for (auto& o : p.objs)
    if (o->steel) picked.push_back(o->steel.get());
  if (picked.empty()) return;

  // A component picked whole is its joint and all it made: the panel shows the joint, or what
  // several of them have in common.
  Ids ids = p.ids;
  bool components = false;
  if (picked.size() == p.objs.size()) {
    std::vector<const steel::Entity*> joints;
    Ids of;
    for (std::size_t i = 0; i < picked.size(); ++i)
      if (picked[i]->as<steel::JointData>()) joints.push_back(picked[i]), of.push_back(p.ids[i]);
    components = !joints.empty() && std::all_of(picked.begin(), picked.end(), [&](const steel::Entity* e) {
      return e->as<steel::JointData>() || std::find(of.begin(), of.end(), e->owner) != of.end();
    });
    if (components) picked = joints, ids = of;
  }

  if (ui.pendingFor != ids) ui.pending.clear(), ui.pendingFor = ids;
  // Keeps a typed value until Modify; typing the value that is there takes it off again.
  // (A box left because something else was picked commits later: that value is not the new pick's.)
  auto stage = [this, ids](const std::string& key, const std::string& v, const std::string& was) {
    App::SteelUi& s = a_.steelUi();
    if (s.pendingFor != ids) return;
    if (v == was) s.pending.erase(key);
    else s.pending[key] = v;
  };
  auto modify = [&](const std::function<void(steel::Entity&)>& put) {
    try {
      Transaction tx(a_.doc_, "Modify");   // all of it is one step to undo
      for (ObjectId id : ids)
        if (auto o = a_.doc_.get(id); o && o->steel) {
          Object n = *o;
          steel::Entity e = *o->steel;
          put(e);
          if (e == *o->steel) continue;
          n.steel = std::make_shared<const steel::Entity>(std::move(e));
          a_.doc_.replace(id, n);
        }
      ui.pending.clear();
    } catch (const std::exception& e) {
      a_.print(e.what());
    }
  };
  auto changedColour = [] { ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.85f, 0.45f, 0.10f, 0.28f)); };

  // ---- a component: its settings, by tab
  if (components) {
    if (const steel::JointData* j = picked[0]->as<steel::JointData>()) {
      const steel::ComponentDef* def = steel::componentByNumber(j->number);
      if (!def) return;
      if (std::any_of(picked.begin(), picked.end(), [&](const steel::Entity* e) { return e->as<steel::JointData>()->number != j->number; })) {
        ImGui::TextWrapped("%zu components of different kinds. Pick ones of one number to change them together.", picked.size());
        return;
      }
      // The first that is not right speaks for all.
      for (const steel::Entity* e : picked)
        if (e->as<steel::JointData>()->state > j->state) j = e->as<steel::JointData>();
      ImGui::Text("%d  %s", def->number, def->name.c_str());
      if (picked.size() > 1) ImGui::SameLine(), ImGui::TextDisabled("(%zu picked)", picked.size());
      const bool ok = j->state == steel::JointData::Ok;
      ImGui::TextColored(ok ? ImVec4(0.3f, 0.75f, 0.35f, 1) : j->state == steel::JointData::Problem ? ImVec4(0.95f, 0.75f, 0.2f, 1) : ImVec4(0.95f, 0.35f, 0.3f, 1),
                         ok ? "OK" : j->state == steel::JointData::Problem ? "Check this connection" : "Failed");
      for (auto& n : j->notes) ImGui::TextWrapped("%s", n.c_str());
      if (modifyBar(!ui.pending.empty()))
        return modify([&](steel::Entity& e) {
          auto* joint = e.as<steel::JointData>();
          if (!joint) return;
          for (const auto& [key, v] : ui.pending)
            if (v.empty()) joint->values.erase(key);
            else joint->values[key] = v;
        });
      std::vector<std::string> tabs;
      for (auto& f : def->fields)
        if (std::find(tabs.begin(), tabs.end(), f.tab) == tabs.end()) tabs.push_back(f.tab);
      for (auto& tab : tabs) {
        if (!props::section(tab.c_str()) || !props::begin(tab.c_str())) continue;
        for (auto& f : def->fields) {
          if (f.tab != tab) continue;
          props::row(f.label.c_str());
          ImGui::PushID(f.key.c_str());
          auto valueOf = [&](const steel::Entity* e) {
            const auto& v = e->as<steel::JointData>()->values;
            const auto it = v.find(f.key);
            return it == v.end() ? std::string() : it->second;
          };
          const std::string first = valueOf(picked[0]);
          const bool differ = std::any_of(picked.begin(), picked.end(), [&](const steel::Entity* e) { return valueOf(e) != first; });
          // (Where they differ nothing typed is what is there, so that back to the default is a change too.)
          const std::string stored = differ ? "\x01" : first;
          const auto held = ui.pending.find(f.key);
          const bool waiting = held != ui.pending.end();
          const std::string now = waiting ? held->second : differ ? "" : stored;
          const std::string blank = differ && !waiting ? "varies" : f.fallback;
          if (waiting) changedColour();
          auto set = [stage, key = f.key, stored](const std::string& v, const Ids&) { stage(key, v, stored); };
          if (!f.choices.empty()) {
            if (ImGui::BeginCombo("##c", now.empty() ? blank.c_str() : now.c_str())) {
              if (ImGui::Selectable(("Default: " + f.fallback).c_str(), now.empty())) set("", ids);
              for (auto& c : f.choices)
                if (ImGui::Selectable(c.c_str(), now == c)) set(c, ids);
              ImGui::EndCombo();
            }
          } else {
            text("##v", now, blank.c_str(), ids, set);   // blank shows what the component picks
          }
          if (waiting) ImGui::PopStyleColor();
          ImGui::PopID();
        }
        props::end();
      }
      return;
    }
  }

  // ---- parts, bolts, welds: what they all have, shown once
  std::vector<std::pair<std::string, std::string>> rows = steel::properties(*picked[0]);
  std::vector<bool> same(rows.size(), true);
  for (std::size_t i = 1; i < picked.size(); ++i) {
    const auto other = steel::properties(*picked[i]);
    for (std::size_t r = 0; r < rows.size(); ++r) {
      const auto it = std::find_if(other.begin(), other.end(), [&](auto& kv) { return kv.first == rows[r].first; });
      if (it == other.end() || it->second != rows[r].second) same[r] = false;
    }
  }

  // A value that the piece would refuse is said at once and not kept.
  auto set = [&](const std::string& key, const std::string& was) {
    // (Kept by the box past this frame, so by id and not by pointer.)
    return [this, stage, key, was, first = ids[0]](const std::string& v, const Ids&) {
      attempt([&] {
        const auto o = a_.doc_.get(first);
        if (!o || !o->steel) return;
        steel::Entity trial = *o->steel;
        if (v != was) steel::setProperty(trial, key, v);
        stage(key, v, was);
      });
    };
  };
  if (modifyBar(!ui.pending.empty()))
    return modify([&](steel::Entity& e) {
      for (const auto& [key, v] : ui.pending)
        if (!(key == "type" && e.as<steel::PartData>())) steel::setProperty(e, key, v);
    });

  if (picked[0]->as<steel::PartData>() && picked.size() == 1) {
    if (ui.marksAt != a_.doc_.contentCounter()) ui.marks = steel::marks(a_.doc_), ui.marksAt = a_.doc_.contentCounter();
    if (props::section("Piece") && props::begin("piece")) {
      const auto m = ui.marks.find(p.ids[0]);
      if (m != ui.marks.end()) {
        props::say("Part mark", m->second.shownPart().c_str());
        props::say("Assembly mark", m->second.shownAssembly().c_str());
      }
      char b[64];
      std::snprintf(b, sizeof b, "%.0f mm", steel::cutLength(*picked[0]));
      props::say("Length", b);
      std::snprintf(b, sizeof b, "%.1f kg", steel::weightOf(*picked[0]));
      props::say("Weight", b);
      std::snprintf(b, sizeof b, "%.2f m2", steel::areaOf(*picked[0]));
      props::say("Paint area", b);
      std::snprintf(b, sizeof b, "%zu", picked[0]->holes.size());
      props::say("Holes", b);
      props::end();
    }
    if (picked[0]->owner != kNoObject) {
      if (ImGui::Button("Open its component")) {
        a_.doc_.clearSelection();
        a_.doc_.select(picked[0]->owner, true);
      }
    }
  }

  const bool part = picked[0]->as<steel::PartData>() != nullptr;
  if (!props::section("Attributes") || !props::begin("steel")) return;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    const std::string& key = rows[r].first;
    if (key == "type" && part) continue;   // Beam or Column: what the piece was made as, not a setting
    const std::string stored = same[r] ? rows[r].second : "";
    const auto held = ui.pending.find(key);
    const bool waiting = held != ui.pending.end(), mixed = !same[r] && !waiting;
    const std::string shown = waiting ? held->second : stored;
    props::row(nameOf(key).c_str());
    ImGui::PushID(key.c_str());
    if (waiting) changedColour();
    if (key == "profile" && part) {
      // Plates take any thickness typed in; members pick from the library.
      const bool plate = picked[0]->as<steel::PartData>()->form == steel::PartData::PlateForm;
      if (plate) text("##v", shown, mixed ? "varies" : "", p.ids, set(key, stored));
      else if (std::string chosen; profileList(ui.profileFilter, mixed ? "varies" : shown, chosen)) set(key, stored)(chosen, p.ids);
    } else if (const auto choices = choicesOf(key, *picked[0]); !choices.empty()) {
      if (ImGui::BeginCombo("##c", mixed ? "varies" : shown.c_str())) {
        for (auto& c : choices)
          if (ImGui::Selectable(c.c_str(), shown == c)) set(key, stored)(c, p.ids);
        ImGui::EndCombo();
      }
    } else {
      text("##v", shown, mixed ? "varies" : "", p.ids, set(key, stored));
    }
    if (waiting) ImGui::PopStyleColor();
    ImGui::PopID();
  }
  props::end();
}

// ---- components -------------------------------------------------------------------------------

void App::steelComponentsPanel() {
  SteelUi& ui = steelUi();
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputTextWithHint("##find", "number or name (144, end plate, base plate)", &ui.componentFilter);
  std::string low = ui.componentFilter;
  for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
  std::vector<std::string> groups;
  for (auto& d : steel::components())
    if (std::find(groups.begin(), groups.end(), d.group) == groups.end()) groups.push_back(d.group);
  for (auto& group : groups) {
    std::vector<const steel::ComponentDef*> shown;
    for (auto& d : steel::components()) {
      std::string name = std::to_string(d.number) + " " + d.name + " " + d.group;
      for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
      if (d.group == group && (low.empty() || name.find(low) != std::string::npos)) shown.push_back(&d);
    }
    if (shown.empty() || !props::section(group.c_str())) continue;
    for (const steel::ComponentDef* d : shown) {
      const std::string label = std::to_string(d->number) + "   " + d->name;
      if (ImGui::Selectable(label.c_str())) startCommand((d->detail ? "SteelDetail " : "SteelConnect ") + std::to_string(d->number));
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pick %s", d->picks.c_str());
    }
  }
}

// ---- the drawing list -------------------------------------------------------------------------

void App::steelDrawingsPanel() {
  SteelUi& ui = steelUi();
  const steel::Project pr = steel::project(doc_);
  if (ImGui::Button("Create drawings")) ImGui::OpenPopup("create");
  if (ImGui::BeginPopup("create")) {
    for (int i = 1; i <= 4; ++i)
      if (ImGui::MenuItem(kTypes[i])) runCommandLine(std::string("SteelCreateDrawings ") + kLetters[i]);
    ImGui::Separator();
    if (ImGui::MenuItem("All of them")) runCommandLine("SteelCreateDrawings All");
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Number")) runCommandLine("NumberModified");
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::Combo("##type", &ui.drawingType, kTypes, 5);
  if (pr.drawings.empty()) {
    ImGui::TextWrapped("No drawings yet. Number the model, then create them.");
    return;
  }
  if (ui.listAt != doc_.contentCounter() || ui.states.size() != pr.drawings.size()) {
    ui.states = steel::drawingStates(doc_, pr.drawings);
    ui.listAt = doc_.contentCounter();
  }
  const float foot = ImGui::GetFrameHeightWithSpacing() * 2;
  if (ImGui::BeginTable("drawings", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                        {0, std::max(80.f, ImGui::GetContentRegionAvail().y - foot)})) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Mark", ImGuiTableColumnFlags_WidthStretch, 0.8f);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.9f);
    ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthStretch, 1.3f);
    ImGui::TableSetupColumn("Rev", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Rev ").x);
    ImGui::TableHeadersRow();
    for (std::size_t i = 0; i < pr.drawings.size(); ++i) {
      const auto& d = pr.drawings[i];
      if (ui.drawingType && d.type != kLetters[ui.drawingType]) continue;
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::PushID(d.id);
      const bool on = ui.chosen.count(d.id);
      if (ImGui::Selectable(d.mark.c_str(), on, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
        if (!ImGui::GetIO().KeyCtrl) ui.chosen.clear();
        if (on && ImGui::GetIO().KeyCtrl) ui.chosen.erase(d.id);
        else ui.chosen.insert(d.id);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) ui.open = d.id, ui.zoom = 1, ui.pan = {0, 0};
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))   // the columns are narrow: the whole of it here
        ImGui::SetTooltip("%s  %s\n%s%s", d.mark.c_str(), d.name.c_str(), ui.states[i].c_str(),
                          (d.issued ? ", issued as " + d.revision : d.revision.empty() ? std::string() : ", changed since it was issued as " + d.revision).c_str());
      if (ImGui::BeginPopupContextItem("row")) {
        if (ImGui::MenuItem("Open")) ui.open = d.id, ui.zoom = 1, ui.pan = {0, 0};
        const bool fine = ui.states[i] == "Up to date";
        if (ImGui::MenuItem(fine ? "Ask AI about this drawing" : "Ask AI why it is out of date"))
          askAssistant(fine ? "About drawing " + d.mark + " (" + d.name + "): "
                            : "Why does drawing " + d.mark + " (" + d.name + ") say \"" + ui.states[i] + "\", and can you bring it up to date?");
        ImGui::EndPopup();
      }
      ImGui::PopID();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(d.name.c_str());
      ImGui::TableNextColumn();
      const bool fine = ui.states[i] == "Up to date";
      const bool stale = fine && !d.issued && !d.revision.empty();   // drawn afresh after it went out: to be issued again
      ImGui::TextColored(fine && !stale ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : ImVec4(0.95f, 0.65f, 0.15f, 1), "%s",
                         stale ? ("Changed since " + d.revision).c_str() : fine && d.issued ? "Issued" : ui.states[i].c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(d.revision.c_str());
    }
    ImGui::EndTable();
  }
  std::string numbers;
  for (int id : ui.chosen) numbers += (numbers.empty() ? "" : ",") + std::to_string(id);
  ImGui::BeginDisabled(ui.chosen.empty());
  if (ImGui::Button("Open")) ui.open = *ui.chosen.begin(), ui.zoom = 1, ui.pan = {0, 0};
  ImGui::SameLine();
  if (ImGui::Button("Delete")) runCommandLine("SteelDeleteDrawings " + numbers), ui.chosen.clear(), ui.open = -1;
  ImGui::SameLine();
  if (ImGui::Button("Issue")) startCommand("SteelIssueDrawings " + numbers);
  ImGui::EndDisabled();
  const char* formats[] = {"pdf", "dxf", "svg"};
  const char* labels[] = {"PDF", "DXF", "SVG"};
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Export");
  for (int i = 0; i < 3; ++i) {
    ImGui::SameLine();
    if (ImGui::Button(labels[i])) {
      // (Beside the model: steelFolder.)
      runCommandLine(std::string("SteelExportDrawings Format=") + formats[i] + " Drawings=" + (numbers.empty() ? "all" : numbers) + " Drawings");
    }
  }
}

// ---- grid names over the views ----------------------------------------------------------------

void App::steelOverlay(const ViewPanel& v, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) const {
  const float u = uiPx();
  auto at = [&](const Vec3& p, ImVec2& out) {
    double sx, sy;
    if (!v.cam.project(p, pw, ph, sx, sy)) return false;
    out = {p0.x + float(sx) / scale, p0.y + float(sy) / scale};
    return true;
  };
  // Seen from the side the lines of one direction stand behind each other: one bubble is shown there,
  // the line the view was turned to, else the nearest.
  std::vector<ImVec2> taken;
  auto bubble = [&](const Vec3& p, const std::string& text) {
    ImVec2 c;
    if (text.empty() || !at(p, c)) return;
    const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
    const float r = std::max(ts.x, ts.y) / 2 + 4 * u;
    for (const ImVec2& t : taken)
      if (std::hypot(t.x - c.x, t.y - c.y) < r) return;
    taken.push_back(c);
    dl->AddCircleFilled(c, r, IM_COL32(255, 255, 255, 215));
    dl->AddCircle(c, r, IM_COL32(60, 70, 90, 255), 0, 1.2f * u);
    dl->AddText({c.x - ts.x / 2, c.y - ts.y / 2}, IM_COL32(20, 20, 20, 255), text.c_str());
  };
  for (auto& [id, o] : doc_.state().objects) {
    if (!o->steel) continue;
    const steel::GridData* g = o->steel->as<steel::GridData>();
    if (!g || !doc_.isVisible(*o, {}) || g->x.empty() || g->y.empty()) continue;
    const double turn = g->angle * 3.14159265358979323846 / 180;
    const double c = std::cos(turn), s = std::sin(turn);
    const double mm = units::mm(doc_);
    auto place = [&](double x, double y, double z) { return (g->origin + Vec3{x * c - y * s, x * s + y * c, z}) / mm; };
    const auto [x0, x1] = std::minmax_element(g->x.begin(), g->x.end());
    const auto [y0, y1] = std::minmax_element(g->y.begin(), g->y.end());
    const double e = g->extension, z = g->z.empty() ? 0 : g->z.front();
    auto name = [](const std::vector<std::string>& n, std::size_t i) { return i < n.size() ? n[i] : std::string(); };
    struct Line {
      Vec3 at;
      std::string name;
      double far;
    };
    for (int axis : {0, 1}) {
      std::vector<Line> lines;
      const auto& places = axis ? g->y : g->x;
      for (std::size_t i = 0; i < places.size(); ++i) {
        const Vec3 p = axis ? place(*x0 - e, places[i], z) : place(places[i], *y0 - e, z);
        const bool turnedTo = steel_ && steel_->lineAxis == axis && steel_->lineIndex == int(i);
        lines.push_back({p, name(axis ? g->yNames : g->xNames, i), turnedTo ? -1e300 : p.dot(v.cam.forward())});
      }
      std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.far < b.far; });
      for (const Line& l : lines) bubble(l.at, l.name);
    }
    ImVec2 before{-1e9f, -1e9f};
    for (std::size_t i = 0; i < g->z.size(); ++i) {
      ImVec2 q;
      if (!at(place(*x1 + e, *y0 - e, g->z[i]), q)) continue;
      if (std::hypot(q.x - before.x, q.y - before.y) < ImGui::GetTextLineHeight()) continue;   // from above they are all one point
      before = q;
      char b[32];
      std::snprintf(b, sizeof b, "%+.0f", g->z[i]);
      dl->AddText(q, IM_COL32(40, 50, 70, 255), b);
    }
  }
}

// ---- a drawing in place of the views -----------------------------------------------------------

bool App::steelDrawingArea(const ImVec2& pos, const ImVec2& size) {
  SteelUi& ui = steelUi();
  if (ui.open < 0) return false;
  const steel::Project pr = steel::project(doc_);
  const steel::DrawingRecord* record = steel::findDrawing(pr, ui.open);
  if (!record) return ui.open = -1, false;
  if (ui.made != doc_.contentCounter() || ui.madeFor != ui.open) {
    try {
      ui.sheet = steel::renderDrawing(doc_, *record);
      ui.problem.clear();
      for (auto& n : ui.sheet.notes) print("Drawing " + record->mark + ": " + n);
    } catch (const std::exception& e) {
      ui.sheet = {};
      ui.problem = e.what();
    }
    ui.made = doc_.contentCounter(), ui.madeFor = ui.open;
  }
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##steeldrawing", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                   ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(pos, {pos.x + size.x, pos.y + size.y}, IM_COL32(120, 122, 126, 255));
  const layouts::Page& page = ui.sheet.page;
  const ImGuiIO& io = ImGui::GetIO();
  const float pad = 20 * uiPx();
  const float fit = std::min((size.x - 2 * pad) / float(page.width), (size.y - 2 * pad - ImGui::GetFrameHeight()) / float(page.height));
  if (ImGui::IsWindowHovered()) {
    if (io.MouseWheel != 0) {   // zoom about the pointer
      const float to = std::clamp(ui.zoom * std::pow(1.2f, io.MouseWheel), 0.5f, 20.f), r = to / ui.zoom;
      const ImVec2 c{pos.x + size.x / 2 + ui.pan.x, pos.y + size.y / 2 + ui.pan.y};
      ui.pan = {ui.pan.x + (io.MousePos.x - c.x) * (1 - r), ui.pan.y + (io.MousePos.y - c.y) * (1 - r)};
      ui.zoom = to;
    }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Left))
      ui.pan = {ui.pan.x + io.MouseDelta.x, ui.pan.y + io.MouseDelta.y};
  }
  const float k = fit * ui.zoom;
  const float ox = pos.x + size.x / 2 + ui.pan.x - float(page.width) * k / 2, oy = pos.y + size.y / 2 + ui.pan.y + float(page.height) * k / 2;
  auto P = [&](double x, double y) { return ImVec2{ox + float(x) * k, oy - float(y) * k}; };
  dl->PushClipRect(pos, {pos.x + size.x, pos.y + size.y}, true);
  dl->AddRectFilled(P(0, page.height), P(page.width, 0), IM_COL32(255, 255, 255, 255));
  ImFont* font = ImGui::GetFont();
  const ImU32 black = IM_COL32(0, 0, 0, 255);
  for (const auto& g : page.groups)
    for (const auto& i : g.items) {
      const float width = std::max(1.0f, float(i.pen.width) * k);
      if (i.kind == layouts::Item::Stroke) {
        for (const auto& path : i.paths) {
          const std::size_t n = path.size();
          for (std::size_t s = 0; n > 1 && (s + 1 < n || (i.closed && s < n)); ++s) {
            const ImVec2 a = P(path[s][0], path[s][1]), b = P(path[(s + 1) % n][0], path[(s + 1) % n][1]);
            if (i.dashes.size() < 2) {
              dl->AddLine(a, b, black, width);
              continue;
            }
            const float len = std::hypot(b.x - a.x, b.y - a.y);
            if (len < 1) continue;
            float at = 0;
            for (std::size_t d = 0; at < len; ++d) {
              const float run = std::max(1.0f, float(i.dashes[d % i.dashes.size()]) * k);
              if (d % 2 == 0) {
                const float e = std::min(len, at + run);
                dl->AddLine({a.x + (b.x - a.x) * at / len, a.y + (b.y - a.y) * at / len}, {a.x + (b.x - a.x) * e / len, a.y + (b.y - a.y) * e / len},
                            IM_COL32(60, 60, 60, 255), width);
              }
              at += run;
            }
          }
        }
      } else if (i.kind == layouts::Item::Fill) {
        for (const auto& path : i.paths)
          if (path.size() == 3) dl->AddTriangleFilled(P(path[0][0], path[0][1]), P(path[1][0], path[1][1]), P(path[2][0], path[2][1]), black);
      } else if (i.kind == layouts::Item::Text) {
        const float px = float(i.height) * k * 1.38f;   // capital height to font size
        if (px < 3) continue;
        const ImVec2 b = P(i.at[0], i.at[1]);
        const ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, 0, i.text.c_str());
        const float a = -float(i.angleDeg) * 3.14159265f / 180, cs = std::cos(a), sn = std::sin(a);
        const int v0 = dl->VtxBuffer.Size;
        dl->AddText(font, px, {b.x - ts.x / 2, b.y - px * 0.8f}, black, i.text.c_str());
        for (int v = v0; v < dl->VtxBuffer.Size; ++v) {
          ImVec2& q = dl->VtxBuffer[v].pos;
          const float x = q.x - b.x, y = q.y - b.y;
          q = {b.x + x * cs - y * sn, b.y + x * sn + y * cs};
        }
      }
    }
  dl->PopClipRect();
  ImGui::SetCursorScreenPos({pos.x + 8, pos.y + 8});
  if (ImGui::Button("Back to the model") || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) ui.open = -1;
  ImGui::SameLine();
  if (ImGui::Button("Fit")) ui.zoom = 1, ui.pan = {0, 0};
  for (int step : {-1, 1}) {
    ImGui::SameLine();
    if (ImGui::Button(step < 0 ? "Previous" : "Next")) {
      const auto at = std::find_if(pr.drawings.begin(), pr.drawings.end(), [&](auto& d) { return d.id == ui.open; }) - pr.drawings.begin();
      const auto n = std::ptrdiff_t(pr.drawings.size());
      ui.open = pr.drawings[std::size_t((at + step + n) % n)].id, ui.zoom = 1, ui.pan = {0, 0};
    }
  }
  ImGui::SameLine();
  if (!ui.problem.empty()) ImGui::TextColored({1, 0.8f, 0.3f, 1}, "%s", ui.problem.c_str());
  else ImGui::TextColored({1, 1, 1, 1}, "%s  %s   %s  1:%.0f   %s", record->mark.c_str(), record->name.c_str(), ui.sheet.size.c_str(), ui.sheet.scale,
                          steel::drawingState(doc_, *record).c_str());
  ImGui::End();
  return true;
}

}  // namespace ak::app
