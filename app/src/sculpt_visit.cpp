// Going in and out of sculpting, and the model beside it. A sculpt is not a room with a door: the mesh stays
// an object of the model, which gets the work so far whenever something wants to read, save or change it. A
// sculpt that is left rests as it is, with its undo, levels, mask, groups and layers, and goes on from there.
#include "app.hpp"

#include "pen_touch.hpp"
#include "sculpt_state.hpp"

#include <algorithm>

namespace ak::app {

namespace {
constexpr std::size_t kRestBytes = std::size_t(1) << 30;   // resting sculpts beside the last one may hold this much

std::string count(std::size_t n) {
  if (n >= 1000000) return std::to_string(n / 1000000) + "." + std::to_string(n / 100000 % 10) + " M";
  if (n >= 10000) return std::to_string(n / 1000) + " k";
  return std::to_string(n);
}
// The mesh and its polygroups, as the shape and user text of an object.
void put(const SculptState& s, Object& o, const sculpt::TriMesh& m) {
  std::map<int, std::string> names;
  for (auto& g : s.session->groups())
    if (!g.name.empty()) names[g.group] = g.name;
  std::string groups;
  o.shape = mesh::toShape(sculpt::toMesh(m, s.origin, names, groups));
  sculpt::keepGroups(o, groups);
}
}  // namespace

bool App::sculptStart(bool quiet) {
  SculptState& s = sculptState();
  if (s.active()) return true;
  auto say = [&](const char* text) {
    if (!quiet) print(text);
    return false;
  };
  if (persona_ != Persona::Model) return say("Sculpting is on the Model 3D screen");
  auto isMesh = [&](ObjectId id) {
    auto o = doc_.get(id);
    return o && o->kind() == GeomKind::Mesh;
  };
  std::vector<ObjectId> ids;
  for (auto id : doc_.selection())
    if (isMesh(id)) ids.push_back(id);
  if (ids.empty())  // the one left last
    for (auto r = s.resting.rbegin(); r != s.resting.rend() && ids.empty(); ++r)
      if (r->project == project_ && isMesh(r->work->id()) && doc_.isSelectable(*doc_.get(r->work->id()))) ids = {r->work->id()};
  if (ids.empty()) {  // the only mesh there is
    for (auto id : doc_.objectIds())
      if (isMesh(id) && !doc_.get(id)->hidden && !doc_.get(id)->locked) ids.push_back(id);
    if (ids.size() != 1)
      return say(ids.empty() ? "Sculpt works on a mesh. Make one with Mesh, or import an OBJ, STL or PLY." : "Select the mesh to sculpt first, or click it");
  }
  bool again = false;
  if (ids.size() == 1)
    if (auto r = std::find_if(s.resting.begin(), s.resting.end(), [&](auto& x) { return x.project == project_ && x.work->id() == ids.front(); }); r != s.resting.end()) {
      SculptRest rest = std::move(*r);
      s.resting.erase(r);
      if (rest.work->enter(doc_)) s.work = std::move(rest.work), s.guides = std::move(rest.guides), again = true;
    }
  if (!s.work) try {
      s.work = std::make_unique<sculpt::InModel>(doc_, ids);
    } catch (const std::exception& e) {
      print(std::string("The mesh could not be opened for sculpting: ") + e.what());
      return false;
    }
  s.session = &s.work->session();
  s.origin = s.work->origin();
  s.project = project_;
  s.trying = false;
  s.layer = std::make_unique<render::SculptLayer>(*s.session, s.origin, s.work->ids());
  penDriver(s.set.penDriver), penListen(true);
  s.stroke = {};
  s.groups.clear(), s.groupsOf = 0, s.ticked.clear(), s.paintGroup = 0, s.pickGroups = false, s.renaming = -1;
  s.note = ids.size() > 1 ? std::to_string(ids.size()) + " meshes are sculpted together, a polygroup each. DynaMesh fuses them, unless polygroups are kept apart." : "";
  doc_.clearSelection();
  subSel_.clear();
  pointsOn_.clear();
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
  showPanel("Sculpt");
  // The brush wall goes in the other side panel, and that one shows it while sculpting.
  s.wallStack = -1;
  if (s.set.newScreen) sculptTab_ = true;
  s.adjust = 0;  // nothing of the last sculpt's gizmo or F drag carries over
  s.gizmo = false, s.gizmoHandle = -1, s.gizmoSeen = std::size_t(-1);
  if (stacks_.size() > 1 && !s.set.newScreen) {
    const auto has = [&](std::size_t k, const char* n) { return std::count(stacks_[k].panels.begin(), stacks_[k].panels.end(), n) > 0; };
    const std::size_t settings = has(0, "Sculpt") ? 0 : 1;
    std::size_t wall = 1 - settings;
    if (has(settings, "Brushes")) wall = settings;
    else if (!has(wall, "Brushes")) stacks_[wall].panels.push_back("Brushes");
    if (wall != settings) {
      auto& list = stacks_[wall].panels;
      s.wallStack = int(wall), s.wallWas = stacks_[wall].open;
      stacks_[wall].open = int(std::find(list.begin(), list.end(), "Brushes") - list.begin());
    }
  }
  if (again) print("Sculpting goes on where you left it: " + count(s.session->triangles()) + " triangles, " + std::to_string(s.session->undoDepth()) + " steps to undo");
  else print("Sculpting " + count(s.session->triangles()) + " triangles. Drag on the mesh to sculpt, off it to turn the view. Esc or any other tool leaves; the work stays.");
  return true;
}

// The state of the tools. The settings stay.
void App::sculptDrop() {
  SculptState& s = *sculpt_;
  sculptTab_ = false;
  s.stroke = {};
  s.trying = false;
  if (s.wallStack >= 0 && s.wallStack < int(stacks_.size())) stacks_[std::size_t(s.wallStack)].open = s.wallWas;
  s.wallStack = -1;
  s.quick = 0, s.palette = false, s.showHoles = false, s.planeShown = 0, s.adjust = 0;
  s.rims.clear(), s.rimsOf = 0, s.offset = s.wall = s.extract = 0, s.polycount = 0;
  s.gizmo = false, s.gizmoHandle = -1;
  penListen(false);
  s.guides.clear(), s.drawGuides = false;
  s.holes.clear(), s.holesOf = 0, s.holePicked = -1, s.pickHole = false, s.weldOf = 0, s.weldAsked = -1;
  s.groups.clear(), s.groupsOf = 0, s.ticked.clear(), s.pickGroups = false;
  s.areaOf = 0, s.pickedOf = 0, s.pickedFor = -1;
  s.layer.reset();
  s.session = nullptr;
  s.work.reset();
  for (auto& v : views_) v.opt.live = nullptr, v.opt.liveVersion = 0;
}

bool App::sculptHolds() const {
  const SculptState& s = *sculpt_;
  return s.stroke.on || s.gizmoHandle >= 0 || s.adjust || s.pickHole || s.drawGuides;
}

bool App::sculptKeep(bool endStroke) {
  if (!sculpting() || visiting_ || sculpt_->project != project_) return true;
  SculptState& s = *sculpt_;
  if (endStroke) {
    if (s.gizmoHandle >= 0) s.session->endTransform(), s.gizmoHandle = -1, s.gizmoSeen = std::size_t(-1);
    s.session->endStroke();
    s.stroke = {};
  }
  try {
    const bool kept = s.work->keep(doc_);
    if (const std::string note = s.work->takeNote(); !note.empty()) print(note);
    return kept;
  } catch (const std::exception& e) {
    print(std::string("The sculpted mesh could not be put into the model: ") + e.what());
    return false;
  }
}

void App::sculptRest() {
  if (!sculpting() || !(sculpt_->work->behind() || sculpt_->work->groupsDue()) || ImGui::IsAnyMouseDown() || doc_.inTransaction()) return;
  // For the copy that autosave keeps. A heavy mesh is written less often.
  const double now = ImGui::GetTime();
  SculptState& s = *sculpt_;
  if (now - lastActive_ < 2 || now - s.keptAt < std::max(15.0, s.keepTook * 100)) return;
  sculptKeep();
  s.keptAt = ImGui::GetTime();
  s.keepTook = s.keptAt - now;
}

bool App::sculptLeave(bool select, const char* why) {
  if (!sculpting()) return true;
  SculptState& s = *sculpt_;
  if (visiting_ || s.project != project_) return false;
  const bool kept = sculptKeep(true);
  if (!kept && doc_.inTransaction()) return false;
  if (!kept && !s.work->behind()) {
    // The object is gone, and the model had all of the work: Undo brings both back.
  } else if (!kept) {
    try {  // it went while there was sculpting the model had not seen
      Object made;
      put(s, made, s.session->finest());
      doc_.add(std::move(made));
      print("The mesh had changed while you sculpted, so the sculpted one was added as a new object");
    } catch (const std::exception&) {
      return false;  // sculptKeep has said why; stay, so that nothing is lost
    }
  }
  const ObjectId id = s.work->id();
  if (kept || !s.work->behind()) {
    s.resting.push_back({project_, std::move(s.work), std::move(s.guides)});
    s.layer.reset();
    std::size_t held = 0;  // the newest rests in any case
    for (std::size_t i = s.resting.size() - 1; i-- > 0;)
      if (held += s.resting[i].work->session().bytes(); held > kRestBytes) {
        print("To save memory, the undo steps and levels of " + std::to_string(i + 1) + " sculpts left earlier were let go; their shapes are in the model");
        s.resting.erase(s.resting.begin(), s.resting.begin() + std::ptrdiff_t(i + 1));
        break;
      }
  }
  sculptDrop();
  if (select && doc_.get(id)) doc_.selectOnly({id});
  print(why ? why : "Out of sculpting; the work is in the model. Sculpt or any brush goes on with it.");
  return true;
}

void App::sculptFollow() {
  if (!sculpting() || visiting_ || sculpt_->project != project_) return;
  SculptState& s = *sculpt_;
  if (s.stroke.on || s.gizmoHandle >= 0 || doc_.inTransaction()) return;   // soon enough when it ends
  const int levels = s.session->levels();
  switch (s.work->follow(doc_)) {
    case sculpt::InModel::Followed::Same: break;
    case sculpt::InModel::Followed::Taken:
      s.gizmoSeen = std::size_t(-1);
      s.note = "The mesh was changed from outside the sculpt. Undo takes that back.";
      if (levels > 1 && s.session->levels() == 1) s.note += " Its faces are new ones, so the levels became one mesh.";
      print(s.note);
      break;
    case sculpt::InModel::Followed::Gone:
      sculptLeave(false, "The sculpted mesh is gone from the model, so sculpting ended. Undo brings it back.");
      break;
  }
}

void App::sculptUndo(bool redo) {
  SculptState& s = *sculpt_;
  s.stroke = {};
  std::string what;
  const bool done = redo ? s.work->redo(doc_, &what) : s.work->undo(doc_, &what);
  s.gizmoSeen = std::size_t(-1);
  s.note.clear();
  if (!done) print(redo ? "Nothing to redo in this sculpt" : "Nothing more to undo in this sculpt. Leave it, and Undo goes on with the model.");
  else if (!what.empty()) print((redo ? "Done again: " : "Taken back: ") + what);
}

void App::sculptDiscard() {
  if (!sculpting()) return print("Nothing is being sculpted. Undo takes back a sculpt that was left.");
  SculptState& s = *sculpt_;
  if (s.gizmoHandle >= 0) s.session->endTransform(), s.gizmoHandle = -1;
  s.stroke = {};
  bool back = false;
  try {
    back = s.work->discard(doc_);
  } catch (const std::exception& e) {
    return print(std::string("The mesh could not be put back: ") + e.what());
  }
  const ObjectId id = s.work->id();
  s.resting.push_back({project_, std::move(s.work), std::move(s.guides)});
  sculptDrop();
  if (doc_.get(id)) doc_.selectOnly({id});
  print(back ? "The mesh is back as it was when you came in. Undo brings the sculpting back." : "Out of sculpting; nothing had changed");
}

void App::sculptSplit() {
  SculptState& s = *sculpt_;
  if (!sculptKeep(true)) return;
  try {
    const auto parts = sculpt::splitParts(s.session->finest());
    if (parts.size() < 2) return print("It is one part already");
    const ObjectId id = s.work->id();
    const auto o = doc_.get(id);
    {
      Transaction t(doc_, "Split sculpt");
      Object first = *o;
      put(s, first, parts.front());
      doc_.replaceShape(id, first.shape, o->names);
      Object with = *doc_.get(id);
      with.userText = first.userText;
      doc_.replace(id, std::move(with));
      for (std::size_t i = 1; i < parts.size(); ++i) {  // each an object of its own on the same layer
        Object made;
        made.layer = o->layer, made.color = o->color, made.material = o->material;
        put(s, made, parts[i]);
        doc_.add(std::move(made));
      }
    }
    sculptLeave(false, (std::to_string(parts.size()) + " parts, each an object of its own. Click one while sculpting to go on with it.").c_str());
  } catch (const std::exception& e) {
    print(std::string("The parts could not be made: ") + e.what());
  }
}

// A command has started. It needs the mouse, so the brush lets go; or it is done, and nothing changes.
void App::sculptTried() {
  if (!sculpting() || !sculpt_->trying) return;
  sculpt_->trying = false;
  if (session_.status() == CommandSession::Status::Collecting) return void(sculptLeave(false));
  doc_.clearSelection();
  sculptFollow();
}

void App::sculptOther(ViewPanel& v, ImVec2 at, std::uint32_t, std::uint32_t) {
  SculptState& s = *sculpt_;
  s.stroke = {};
  const auto hit = v.vr->pick(doc_, v.cam, int(at.x), int(at.y), int(3 * uiPx()));
  auto o = hit ? doc_.get(hit.id) : nullptr;
  const auto& mine = s.work->ids();
  if (!o || o->kind() != GeomKind::Mesh || !doc_.isSelectable(*o) || std::count(mine.begin(), mine.end(), hit.id)) return;
  if (!sculptLeave(false, "On to the mesh you clicked")) return;
  doc_.selectOnly({hit.id});
  sculptStart();
}

}  // namespace ak::app
