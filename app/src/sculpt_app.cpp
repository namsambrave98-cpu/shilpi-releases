// The Sculpt screen parts of the app: entering and leaving, the brush under the pen or mouse, the
// shelf over the view and the Sculpt panel. The work on the mesh is in akriti_core (sculpt/).
#include "app.hpp"

#include "file_dialog.hpp"
#include "pick_box.hpp"
#include "pen_touch.hpp"
#include "sculpt_state.hpp"
#include "settings.hpp"

#include <akriti/sculpt/bridge.hpp>

#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <span>
#include <sstream>

namespace ak::app {

using sculpt::Brush;
using sculpt::V3;

namespace {
constexpr float kPiF = 3.14159265f;

bool same(const std::string& a, const char* b) {
  const std::string s = b;
  return a.size() == s.size() && std::equal(a.begin(), a.end(), s.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

std::string thousands(std::size_t n) {
  if (n >= 1000000) return std::to_string(n / 1000000) + "." + std::to_string(n / 100000 % 10) + " M";
  if (n >= 10000) return std::to_string(n / 1000) + " k";
  return std::to_string(n);
}

// How the pen is set, kept from one start to the next.
void readPen(SculptSettings& s) {
  std::ifstream f(settingsFolder() / "sculpt-pen.txt");
  std::string tag;
  int d = 0;
  bool strength = true, size = false;
  float soft = 50;
  if (!(f >> tag >> strength >> size >> soft >> d) || tag != "pen1") return;
  s.pressureIntensity = strength, s.pressureSize = size, s.penSoftness = std::clamp(soft, 0.0f, 100.0f);
  s.penDriver = PenDriver(std::clamp(d, 0, int(PenDriver::Count) - 1));
}
void writePen(const SculptSettings& s) {
  std::ofstream(settingsFolder() / "sculpt-pen.txt", std::ios::trunc)
      << "pen1 " << s.pressureIntensity << ' ' << s.pressureSize << ' ' << s.penSoftness << ' ' << int(s.penDriver) << '\n';
}

// Brushes saved under a name, one line each in the settings folder.
void readPresets(SculptState& s) {
  if (s.presetsRead) return;
  s.presetsRead = true;
  std::ifstream f(settingsFolder() / "sculpt-brushes.txt");
  sculpt::BrushPreset p;
  for (std::string line; std::getline(f, line);)
    if (sculpt::readPreset(line, p)) s.presets.push_back(p);
}
bool writePresets(const SculptState& s) {
  std::ofstream f(settingsFolder() / "sculpt-brushes.txt", std::ios::trunc);
  for (const auto& p : s.presets) f << sculpt::writePreset(p) << '\n';
  return f.good();
}
bool savePreset(SculptState& s, const std::string& name) {
  readPresets(s);
  const int b = int(s.set.brush);
  const sculpt::BrushPreset p{name, s.set.brush, s.set.size, s.set.intensity[b], s.set.focal[b], s.set.feel[b]};
  auto it = std::find_if(s.presets.begin(), s.presets.end(), [&](const auto& q) { return same(q.name, name.c_str()); });
  if (it != s.presets.end()) *it = p;
  else s.presets.push_back(p);
  return writePresets(s);
}
void usePreset(SculptState& s, const sculpt::BrushPreset& p) {
  const int b = int(p.brush);
  s.set.brush = p.brush, s.set.size = p.size, s.set.intensity[b] = p.intensity, s.set.focal[b] = p.focal, s.set.feel[b] = p.feel;
}
}  // namespace

SculptSettings::SculptSettings() {
  for (int i = 0; i < kBrushes; ++i) intensity[i] = 0.25f, focal[i] = 0, alpha[i] = -1;
  auto at = [](Brush b) { return std::size_t(b); };
  intensity[at(Brush::Clay)] = 0.4f, intensity[at(Brush::ClayBuildup)] = 0.35f, intensity[at(Brush::Move)] = 1.0f;
  intensity[at(Brush::SnakeHook)] = 1.0f, intensity[at(Brush::Smooth)] = 0.5f, intensity[at(Brush::Mask)] = 1.0f;
  intensity[at(Brush::HPolish)] = 0.5f, intensity[at(Brush::TrimDynamic)] = 0.5f, intensity[at(Brush::Flatten)] = 0.5f;
  intensity[at(Brush::DamStandard)] = 0.3f, intensity[at(Brush::Nudge)] = 0.5f;
  focal[at(Brush::Move)] = -20, focal[at(Brush::DamStandard)] = 30;
  intensity[at(Brush::ClayStrips)] = 0.5f, intensity[at(Brush::Scrape)] = 0.5f, intensity[at(Brush::Fill)] = 0.5f;
  intensity[at(Brush::ScrapePlanes)] = 0.5f, intensity[at(Brush::ElasticMove)] = 1.0f, intensity[at(Brush::MoveTopological)] = 1.0f;
  intensity[at(Brush::Blob)] = 0.3f, intensity[at(Brush::Magnify)] = 0.3f, intensity[at(Brush::Twist)] = 1.0f, intensity[at(Brush::Relax)] = 0.5f;
  intensity[at(Brush::Morph)] = 0.5f;
  focal[at(Brush::MoveTopological)] = -20;
}

SculptState& App::sculptState() {
  if (!sculpt_) sculpt_ = std::make_shared<SculptState>(), readPen(sculpt_->set);
  return *sculpt_;
}

bool App::sculpting() const { return sculpt_ && sculpt_->active(); }

bool App::sculptStart() {
  SculptState& s = sculptState();
  if (s.active()) return true;
  if (persona_ != Persona::Model) {
    print("Sculpting is on the Model 3D screen");
    return false;
  }
  std::vector<ObjectId> ids;
  for (auto id : doc_.selection())
    if (auto o = doc_.get(id); o && o->kind() == GeomKind::Mesh) ids.push_back(id);
  if (ids.empty()) {  // the only mesh there is
    for (auto id : doc_.objectIds())
      if (auto o = doc_.get(id); o && o->kind() == GeomKind::Mesh && !o->hidden && !o->locked) ids.push_back(id);
    if (ids.size() != 1) {
      print(ids.empty() ? "Sculpt works on a mesh. Make one with Mesh, or import an OBJ, STL or PLY." : "Select the mesh to sculpt first");
      return false;
    }
  }
  try {
    std::vector<MeshPtr> meshes;
    BBox box;
    for (auto id : ids) {
      meshes.push_back(mesh::of(doc_.get(id)->shape));
      for (auto& p : meshes.back()->v) box.add(p);
    }
    s.origin = box.center();
    s.ids = ids;
    s.original = meshes.front();
    // The polygroups each was kept with; several meshes are told apart by at least one of their own each.
    std::map<int, std::string> names;
    int top = 0;
    auto grouped = [&](std::size_t i, sculpt::TriMesh& t, const std::vector<int>& faceOf) {
      const auto o = doc_.get(ids[i]);
      const auto kept = o->userText.find(sculpt::kGroupsKey);
      std::vector<std::uint16_t> ofFace;
      std::map<int, std::string> own;
      const bool read = kept != o->userText.end() && sculpt::readGroups(kept->second, *meshes[i], ofFace, own);
      if (!read && ids.size() == 1) return;
      t.group.assign(t.t.size(), 0);
      if (!read) {
        t.group.assign(t.t.size(), std::uint16_t(std::min(++top, 65535)));
        names[top] = o->name;
        return;
      }
      std::map<int, int> as;                     // numbers of one mesh do not run into another's
      for (std::size_t f = 0; f < t.t.size(); ++f) {
        const int g = ofFace[std::size_t(faceOf[f])];
        if (ids.size() == 1) {
          t.group[f] = std::uint16_t(g);
          continue;
        }
        auto [at, fresh] = as.try_emplace(g, 0);
        if (fresh) at->second = std::min(++top, 65535), names[top] = own.count(g) ? own[g] : g ? std::string() : o->name;
        t.group[f] = std::uint16_t(at->second);
      }
      if (ids.size() == 1) names = own;
    };
    if (meshes.size() == 1) {
      s.before = sculpt::fromMesh(*meshes.front(), s.origin, &s.pointOf, &s.faceOf);
      grouped(0, s.before, s.faceOf);
    } else {
      std::vector<sculpt::TriMesh> parts;
      for (auto& m : meshes) {
        std::vector<int> faceOf;
        parts.push_back(sculpt::fromMesh(*m, s.origin, nullptr, &faceOf));
        grouped(parts.size() - 1, parts.back(), faceOf);
      }
      std::vector<const sculpt::TriMesh*> ptr;
      for (auto& p : parts) ptr.push_back(&p);
      s.before = sculpt::join(ptr);
      s.pointOf.clear();
    }
    s.session = std::make_unique<sculpt::Session>(s.before);
    for (auto& [g, name] : names)
      if (!name.empty()) s.session->nameGroup(g, name);
  } catch (const std::exception& e) {
    s.session.reset();
    print(std::string("The mesh could not be opened for sculpting: ") + e.what());
    return false;
  }
  s.revisions.clear();
  for (auto id : ids) s.revisions.push_back(doc_.get(id)->revision);
  s.layer = std::make_unique<render::SculptLayer>(*s.session, s.origin, s.ids);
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
  print("Sculpting " + thousands(s.session->triangles()) + " triangles. Drag on the mesh to sculpt, off it to turn the view. Done keeps the work.");
  return true;
}

void App::sculptFinish(bool keep) {
  if (!sculpting()) return;
  sculptTab_ = false;
  SculptState& s = *sculpt_;
  s.session->endStroke();
  s.stroke = {};
  if (keep && (s.session->changed() || s.splitOnDone)) {
    try {
      std::vector<sculpt::TriMesh> parts;
      if (s.splitOnDone) parts = sculpt::splitParts(s.session->finest());
      std::map<int, std::string> names;
      for (auto& g : s.session->groups()) names[g.group] = g.name;
      // The polygroups go with the object, for the next time it is sculpted.
      auto kept = [&](const Mesh& m, const std::vector<std::uint16_t>& ofFace) {
        std::string text = sculpt::writeGroups(m, ofFace, names);
        if (text.size() > 8u << 20) text.clear(), print("The polygroups are too finely mixed to be kept with the mesh");
        return text;
      };
      auto made_ = [&](const sculpt::TriMesh& t, std::string& text) {
        std::vector<int> triOf;
        Mesh m = sculpt::toMesh(t, s.origin, &triOf);
        std::vector<std::uint16_t> ofFace;
        for (int f : triOf) ofFace.push_back(std::uint16_t(t.groupAt(std::size_t(f))));
        text = kept(m, ofFace);
        return m;
      };
      std::string text;
      Mesh out;
      if (parts.size() > 1) out = made_(parts.front(), text);
      else if (s.session->sameTopology() && s.ids.size() == 1) {
        out = sculpt::moved(*s.original, s.before, s.session->positions(), s.pointOf, s.origin);
        std::vector<std::uint16_t> ofFace(out.f.size(), 0);
        for (std::size_t f = 0; f < s.faceOf.size(); ++f) ofFace[std::size_t(s.faceOf[f])] = std::uint16_t(s.session->groupOf(int(f)));
        text = kept(out, ofFace);
      } else out = made_(s.session->finest(), text);
      auto keep_ = [](Object& o, const std::string& t) {
        if (t.empty()) o.userText.erase(sculpt::kGroupsKey);
        else o.userText[sculpt::kGroupsKey] = t;
      };
      TopoDS_Shape shape = mesh::toShape(std::move(out));
      Transaction t(doc_, "Sculpt");
      if (auto o = doc_.get(s.ids.front()); o && o->revision == s.revisions.front()) {
        doc_.replaceShape(s.ids.front(), shape, o->names);
        Object with = *doc_.get(s.ids.front());
        keep_(with, text);
        if (with.userText != o->userText) doc_.replace(s.ids.front(), std::move(with));
        for (std::size_t i = 1; i < s.ids.size(); ++i) doc_.remove(s.ids[i]);
      } else {
        // The object was changed or deleted meanwhile: the sculpted mesh is kept beside it.
        Object made;
        made.shape = shape;
        keep_(made, text);
        doc_.add(std::move(made));
        print("The mesh had changed while you sculpted, so the sculpted one was added as a new object");
      }
      // The other parts, each an object of its own on the same layer.
      for (std::size_t i = 1; i < parts.size(); ++i) {
        Object made;
        if (auto o = doc_.get(s.ids.front())) made.layer = o->layer, made.color = o->color, made.material = o->material;
        std::string own;
        made.shape = mesh::toShape(made_(parts[i], own));
        keep_(made, own);
        doc_.add(std::move(made));
      }
      if (parts.size() > 1) print(std::to_string(parts.size()) + " parts, each an object of its own");
    } catch (const std::exception& e) {
      print(std::string("The sculpted mesh could not be written back: ") + e.what());
      return;  // stay in the tool, so that nothing is lost
    }
    print("Sculpt kept. Undo takes it back.");
  }
  if (s.wallStack >= 0 && s.wallStack < int(stacks_.size())) stacks_[std::size_t(s.wallStack)].open = s.wallWas;
  s.wallStack = -1;
  s.quick = 0, s.palette = false, s.showHoles = false, s.planeShown = 0;
  s.rims.clear(), s.rimsOf = 0, s.offset = s.wall = s.extract = 0, s.polycount = 0;
  penListen(false);
  s.guides.clear(), s.drawGuides = false;
  s.holes.clear(), s.holesOf = 0, s.holePicked = -1, s.pickHole = s.splitOnDone = false, s.weldOf = 0, s.weldAsked = -1;
  s.layer.reset();
  s.session.reset();
  s.before = {}, s.pointOf = {}, s.faceOf = {}, s.original.reset();
  s.groups.clear(), s.groupsOf = 0, s.ticked.clear(), s.pickGroups = false;
  for (auto& v : views_) v.opt.live = nullptr, v.opt.liveVersion = 0;
}

// The shape of the other meshes that are shown is taken over where they lie near.
void App::sculptProject(float distance) {
  SculptState& s = *sculpt_;
  std::vector<sculpt::TriMesh> parts;
  for (auto id : doc_.objectIds()) {
    auto o = doc_.get(id);
    if (!o || o->kind() != GeomKind::Mesh || o->hidden || std::count(s.ids.begin(), s.ids.end(), id)) continue;
    parts.push_back(sculpt::fromMesh(*mesh::of(o->shape), s.origin));
  }
  if (parts.empty()) return print("ProjectFrom takes the shape of other meshes that are shown; there is none");
  std::vector<const sculpt::TriMesh*> ptr;
  for (auto& p : parts) ptr.push_back(&p);
  const sculpt::Box3 b = s.session->box();
  if (!(distance > 0)) distance = (b.hi - b.lo).length() * 0.05f;
  if (!s.session->projectFrom(sculpt::join(ptr), distance)) print("No other mesh lies near enough to project from");
}

void App::sculptFrame() {
  if (!sculpting()) return;
  SculptState& s = *sculpt_;
  // The object went away (a new file, an import over it): there is nothing to sculpt any more.
  if (!doc_.get(s.ids.front())) {
    print("The sculpted mesh is gone from the model, so sculpting ended");
    sculptFinish(false);
    return;
  }
  if (s.planeShown > 0) --s.planeShown;
  if (const std::string note = s.session->takeNote(); !note.empty()) print(note);
  if (persona_ != Persona::Model) sculptFinish(true);
}

// ---- commands ------------------------------------------------------------------------------------

bool App::sculptIntercept(const std::string& line) {
  const std::size_t gap = line.find(' ');
  const std::string head = line.substr(0, gap);
  std::string rest = gap == std::string::npos ? "" : line.substr(gap + 1);
  while (!rest.empty() && rest.back() == ' ') rest.pop_back();
  auto number = [&](float def) { return rest.empty() ? def : float(std::atof(rest.c_str())); };
  if (same(head, "Sculpt")) {
    if (sculpting()) sculptFinish(true);
    else sculptStart();
    return true;
  }
  if (same(head, "SculptDone")) return sculptFinish(true), true;
  if (same(head, "SculptCancel")) return sculptFinish(false), true;
  if (same(head, "SculptBrush")) {
    for (int b = 0; b < SculptSettings::kBrushes; ++b)
      if (same(rest, sculpt::brushName(Brush(b)))) {
        sculptState().set.brush = Brush(b);
        sculptStart();
        return true;
      }
    print("SculptBrush: Standard, Clay, ClayBuildup, Move, SnakeHook, Inflate, Pinch, Crease, DamStandard, Flatten, hPolish, TrimDynamic, Layer, Nudge, Smooth, Mask, PaintGroup, ClayStrips, Scrape, Fill, ScrapePlanes, ElasticMove, MoveTopological, Blob, Magnify, Twist, Relax or Morph");
    return true;
  }
  if (same(head, "BrushFalloff")) {
    SculptSettings& set = sculptState().set;
    for (int f = 0; f < int(sculpt::Falloff::Count); ++f)
      if (same(rest, sculpt::falloffName(sculpt::Falloff(f)))) return set.feel[int(set.brush)].falloff = sculpt::Falloff(f), true;
    print("BrushFalloff: Smooth, Sphere, Root, Sharp, Linear, Constant or Own");
    return true;
  }
  if (same(head, "Accumulate")) {
    SculptSettings& set = sculptState().set;
    bool& on = set.feel[int(set.brush)].accumulate;
    on = !on;
    print(on ? "Strokes pile up" : "A stroke goes no farther than one stamp");
    return true;
  }
  if (same(head, "AutoMask")) {
    SculptSettings& set = sculptState().set;
    sculpt::BrushFeel& f = set.feel[int(set.brush)];
    bool* on = same(rest, "Part") ? &f.byPart : same(rest, "Group") ? &f.byGroup : same(rest, "Rim") ? &f.byRim : same(rest, "Reach") ? &f.byReach : nullptr;
    if (!on) return print("AutoMask: Part, Group, Rim or Reach"), true;
    *on = !*on;
    print("AutoMask " + rest + (*on ? " on" : " off"));
    return true;
  }
  if (same(head, "PlaneOffset")) {
    SculptSettings& set = sculptState().set;
    return set.feel[int(set.brush)].planeOffset = std::clamp(number(0), -0.5f, 0.5f), true;
  }
  if (same(head, "SaveBrush") || same(head, "LoadBrush") || same(head, "DeleteBrush")) {
    SculptState& st = sculptState();
    readPresets(st);
    if (rest.empty()) return print(head + " needs a name"), true;
    if (same(head, "SaveBrush")) return print(savePreset(st, rest) ? "Brush saved as " + rest : "Could not write the brush file"), true;
    auto it = std::find_if(st.presets.begin(), st.presets.end(), [&](const auto& p) { return same(p.name, rest.c_str()); });
    if (it == st.presets.end()) return print("No saved brush called " + rest), true;
    if (same(head, "LoadBrush")) return usePreset(st, *it), sculptStart(), true;
    st.presets.erase(it);
    writePresets(st);
    return true;
  }
  if (same(head, "SculptNewScreen")) {
    SculptSettings& set = sculptState().set;
    set.newScreen = !set.newScreen;
    print(set.newScreen ? "The sculpt screen (start the sculpt again to see all of it)" : "The sculpt screen as it was before");
    return true;
  }
  if (same(head, "SculptSize")) return sculptState().set.size = std::clamp(number(60), 1.0f, 1000.0f), true;
  if (same(head, "PolyFrame")) return sculptState().set.polyframe = !sculptState().set.polyframe, true;
  if (same(head, "Sculptris")) return sculptState().set.dyntopo = !sculptState().set.dyntopo, print(sculptState().set.dyntopo ? "Sculptris Pro on" : "Sculptris Pro off"), true;
  if (!sculpting()) return false;
  SculptState& s = *sculpt_;
  if (same(head, "Undo") || same(head, "U")) {
    if (!s.session->undo()) print("Nothing to undo in this sculpt");
    return true;
  }
  if (same(head, "SculptGizmo")) return s.gizmo = !s.gizmo, s.gizmoSeen = std::size_t(-1), true;
  if (same(head, "Deform") || same(head, "SurfaceNoise")) {
    std::istringstream in(rest);
    std::string form = "Noise", axis;
    if (same(head, "Deform")) in >> form;
    float amount = 50;
    in >> amount >> axis;
    sculpt::FormChange c;
    int f = 0;
    while (f < int(sculpt::Form::Count) && !same(form, sculpt::formName(sculpt::Form(f)))) ++f;
    if (f == int(sculpt::Form::Count)) return print("Deform: Smooth, Relax, Inflate, Polish, PolishByFeatures, Sharpen, Noise, Bend, Twist, Taper or Stretch, then an amount -100..100"), true;
    c.form = sculpt::Form(f), c.amount = amount / 100, c.axis = s.formAxis;
    if (same(head, "SurfaceNoise")) {  // the second number is how far apart the features are
      c.size = axis.empty() ? s.noiseSize : float(std::atof(axis.c_str()));
      c.alpha = s.alphaAt(s.set.alpha[int(s.set.brush)]);
    } else if (!axis.empty()) {
      c.axis = same(axis, "X") ? 0 : same(axis, "Y") ? 1 : 2;
    }
    if (!s.session->deform(c)) print("Nothing to move: the mesh is masked or the amount is zero");
    return true;
  }
  if (same(head, "ProjectFrom")) return sculptProject(number(0)), true;
  if (same(head, "MorphStore")) return s.session->storeMorph(), print("Morph target stored"), true;
  if (same(head, "MorphSwitch")) return print(s.session->switchMorph() ? "Switched with the morph target" : "No morph target is stored"), true;
  if (same(head, "MorphDelete")) return s.session->deleteMorph(), true;
  if (same(head, "LayerNew")) {
    s.session->addLayer(rest.empty() ? "Layer " + std::to_string(s.session->layers().size() + 1) : rest);
    return true;
  }
  if (same(head, "LayerStop")) return s.session->stopRecording(), true;
  if (same(head, "LayerRecord") || same(head, "LayerStrength") || same(head, "LayerDelete") || same(head, "LayerBake")) {
    std::istringstream in(rest);
    int n = 0;
    float percent = 100;
    in >> n >> percent;
    const int i = n - 1;
    if (i < 0 || i >= int(s.session->layers().size())) return print(head + " needs the number of a layer, from 1"), true;
    if (same(head, "LayerRecord")) s.session->recordLayer(i);
    else if (same(head, "LayerDelete")) s.session->deleteLayer(i);
    else if (same(head, "LayerBake")) s.session->bakeLayer(i);
    else if (s.session->layers()[std::size_t(i)].recording) print("Stop recording before setting the strength");
    else s.session->setLayerStrength(i, percent / 100);
    return true;
  }
  if (same(head, "Redo")) {
    if (!s.session->redo()) print("Nothing to redo in this sculpt");
    return true;
  }
  // The whole-mesh tools work on what is being sculpted.
  // `coarse`: the result can be the coarse level under levels that take the old detail.
  auto tool = [&](const char* what, const std::function<sculpt::TriMesh(const sculpt::TriMesh&)>& f, bool coarse = false) {
    try {
      const bool had = s.session->levels() > 1;
      const sculpt::TriMesh out = f(s.session->finest());
      if (out.t.empty()) throw std::runtime_error("nothing would be left");
      if (coarse && (had || s.set.keepLevels)) {
        s.session->replaceAndRelevel(out);
        s.note = std::string(what) + ": " + std::to_string(s.session->levels()) + " levels, " + thousands(out.t.size()) + " to " + thousands(s.session->triangles()) + " triangles";
      } else {
        s.session->replace(out);
        s.note = std::string(what) + ": " + thousands(out.t.size()) + " triangles" + (had ? ". The levels became one mesh." : "");
      }
    } catch (const std::exception& e) {
      s.note = std::string(what) + " did not work: " + e.what();
    }
    print(s.note);
    return true;
  };
  if (same(head, "DynaMesh"))
    return tool("DynaMesh", [&](const sculpt::TriMesh& m) {
      sculpt::DynaMeshOptions o;
      o.resolution = rest.empty() ? s.set.dynaResolution : std::clamp(int(number(256)), 16, sculpt::kMaxResolution);
      o.project = s.set.dynaProject;
      o.keep.sharp = s.set.dynaSharp, o.keep.angle = s.set.dynaAngle;
      o.closeHoles = s.set.dynaCloseHoles;
      o.apart = s.set.dynaApart;
      o.detail = sculpt::extraDetail(float(s.set.dynaExtra));
      return sculpt::dynamesh(m, o);
    }, true);
  if (same(head, "ZRemesher"))
    return tool("ZRemesher", [&](const sculpt::TriMesh& m) {
      sculpt::RemeshOptions o;
      const int faces = rest.empty() ? s.set.remeshFaces : std::clamp(int(number(10000)), 4, 4000000);
      o.target = std::size_t(faces) * (s.set.remeshQuads ? 2 : 1);
      o.quads = s.set.remeshQuads;
      if (!o.quads) return sculpt::remesh(m, o);
      o.adapt = float(s.set.remeshAdapt) / 100, o.maskDensity = s.set.remeshDense, o.keepGroups = s.set.remeshGroups;
      if (s.set.remeshMirror) o.mirror = int(s.set.symX) | int(s.set.symY) << 1 | int(s.set.symZ) << 2;
      if (s.set.worldCentre) o.mirrorAt = {float(-s.origin.x), float(-s.origin.y), float(-s.origin.z)};
      for (auto& line : s.guides) {
        o.guides.emplace_back();
        for (auto& p : line) o.guides.back().push_back(p.first);
      }
      return sculpt::quadFlow(m, o);
    }, true);
  if (same(head, "DecimationMaster") || same(head, "Decimate"))
    return tool("Decimation", [&](const sculpt::TriMesh& m) {
      sculpt::DecimateOptions o;
      const float pct = std::clamp(rest.empty() ? s.set.decimatePercent : number(25), 0.1f, 100.0f);
      o.target = std::size_t(double(m.t.size()) * pct / 100);
      return sculpt::decimate(m, o);
    }, true);
  auto say = [&](std::string text) {
    s.note = std::move(text);
    print(s.note);
    return true;
  };
  // ---- what is shown, held, grouped and creased
  sculpt::Session& ss = *s.session;
  auto hid = [&](bool did) {
    return say(!did ? "Nothing to change" : ss.hiddenTriangles() ? thousands(ss.hiddenTriangles()) + " triangles are hidden" : "Everything is shown");
  };
  if (same(head, "ShowAll") || same(head, "VisShowAll")) return hid(ss.showAll());
  if (same(head, "VisInvert")) return hid(ss.invertVisible());
  if (same(head, "VisGrow")) return hid(ss.growVisible());
  if (same(head, "VisShrink")) return hid(ss.shrinkVisible());
  if (same(head, "DeleteHidden")) {
    if (ss.levels() > 1) return say("Delete the other levels first: faces cannot be taken away under levels");
    const std::size_t n = ss.deleteHidden();
    return say(n ? "Deleted " + thousands(n) + " hidden triangles" : "Nothing is hidden");
  }
  auto groups = [&](int n) { return say(n > 0 ? std::to_string(n) + (n == 1 ? " polygroup" : " polygroups") + ". PolyFrame (Shift+F) shows them." : "Nothing to group"); };
  if (same(head, "GroupVisible")) return groups(ss.groupVisible() > 0 ? 1 : 0);
  if (same(head, "GroupMasked")) return say(ss.groupMasked() ? "The masked faces are a polygroup now" : "Nothing is masked");
  if (same(head, "AutoGroups")) return groups(ss.autoGroups());
  if (same(head, "GroupsByNormals")) return groups(ss.groupsByNormals(number(s.set.groupAngle)));
  if (same(head, "GroupsByCreases")) return groups(ss.groupsByCreases());
  // One polygroup at a time, by its number in the list.
  if (same(head, "WrapGroups")) {
    if (!rest.empty()) s.set.wrap = true, s.set.wrapGap = std::max(0.0f, number(0));
    else s.set.wrap = !s.set.wrap;
    if (!s.set.wrap) return say("Strokes pass through the other polygroups again");
    s.set.dynaApart = s.set.groupColours = true;
    std::string made;
    if (ss.groups().size() < 2) {
      if (ss.looseParts() < 2) return say("On, but there is only one piece and one polygroup so far. Add another for strokes to keep clear of.");
      made = " Each loose part is a polygroup now.";
      ss.autoGroups();
    }
    return say("Strokes stay on the polygroup they begin on and wrap round the others." + made);
  }
  if (same(head, "GroupNew")) {
    s.paintGroup = ss.newGroup(rest), s.set.brush = Brush::PaintGroup, s.set.groupColours = true, s.groupsOf = 0;
    return say("Paint the new polygroup with the brush");
  }
  if (same(head, "GroupMerge") || same(head, "GroupName") || same(head, "GroupPaint") || same(head, "GroupHide") || same(head, "GroupShow") || same(head, "GroupLift")) {
    std::istringstream in(rest);
    std::vector<int> list;
    int g = -1;
    if (in >> g) list.push_back(g);
    if (g < 0) return say(head + " needs the number of a polygroup");
    if (same(head, "GroupName")) {
      std::string name;
      std::getline(in >> std::ws, name);
      ss.nameGroup(g, name), s.groupsOf = 0;
      return true;
    }
    if (same(head, "GroupPaint")) return s.paintGroup = g, s.set.brush = Brush::PaintGroup, true;
    if (same(head, "GroupHide") || same(head, "GroupShow")) return hid(ss.showGroup(g, same(head, "GroupShow")));
    if (same(head, "GroupLift")) {
      std::size_t left = 0;
      const std::size_t n = ss.liftClear(g, s.set.wrapGap, &left);
      return say(n ? "It rests on the others now" : left ? "It goes too deep into another to be lifted off. Move it out a little first." : "It is clear of the others already");
    }
    for (int more = 0; in >> more;) list.push_back(more);
    if (list.size() < 2) return say("GroupMerge needs two numbers or more: the others go into the first");
    if (!ss.mergeGroups(list, g)) return say("Nothing to merge");
    if (std::count(list.begin(), list.end(), s.paintGroup)) s.paintGroup = g;
    s.ticked.clear(), s.groupsOf = 0;
    return say("Merged into one polygroup. DynaMesh fuses its pieces where they touch.");
  }
  auto creases = [&](std::size_t n) { return say(n ? "Creases changed on " + thousands(n) + " sides of faces" : "No creases to change"); };
  if (same(head, "CreaseByAngle")) return creases(ss.creaseByAngle(number(s.set.creaseAngle)));
  if (same(head, "CreasePG")) return creases(ss.creaseGroupBorders());
  if (same(head, "UnCreaseAll")) return creases(ss.uncreaseAll());
  if (same(head, "MaskClear")) return ss.fillMask(0), true;
  if (same(head, "MaskAll")) return ss.fillMask(1), true;
  if (same(head, "MaskInvert")) return ss.invertMask(), true;
  if (same(head, "MaskBlur")) return ss.blurTheMask(false), true;
  if (same(head, "MaskSharpen")) return ss.blurTheMask(true), true;
  if (same(head, "MaskGrow")) return ss.growMask(), true;
  if (same(head, "MaskShrink")) return ss.shrinkMask(), true;
  if (same(head, "MaskByCavity")) return ss.maskByCavity(), true;
  if (same(head, "MaskBySmoothness")) return ss.maskBySmoothness(), true;
  if (same(head, "MaskBorders")) return ss.maskByLines(true, false, false), true;
  if (same(head, "MaskGroupBorders")) return ss.maskByLines(false, true, false), true;
  if (same(head, "MaskCreases")) return ss.maskByLines(false, false, true), true;
  auto levelNow = [&] {
    return "Level " + std::to_string(s.session->level()) + " of " + std::to_string(s.session->levels()) + ", " + thousands(s.session->triangles()) + " triangles";
  };
  if (same(head, "DivideMesh")) {
    if (s.session->level() < s.session->levels()) return say("Go to the highest level first, then divide");
    if (!s.session->divide(!same(rest, "Flat"))) return say("That would pass " + std::to_string(sculpt::kMaxTriangles / 1000000) + " million triangles");
    return say(levelNow());
  }
  if (same(head, "SDivLower") || same(head, "SDivHigher") || same(head, "SDivLevel")) {
    const int to = same(head, "SDivLevel") ? int(number(1)) : s.session->level() + (same(head, "SDivLower") ? -1 : 1);
    if (!s.session->goTo(to) && s.session->levels() == 1) return say("There is one level. Divide makes a finer one.");
    return say(levelNow());
  }
  if (same(head, "SDivDeleteLower")) return say(s.session->deleteLower() ? "Lower levels deleted. " + levelNow() : "There is no lower level");
  if (same(head, "SDivDeleteHigher")) return say(s.session->deleteHigher() ? "Higher levels deleted. " + levelNow() : "There is no higher level");
  if (same(head, "Polycount"))
    return tool("Triangle count", [&](const sculpt::TriMesh& m) {
      return sculpt::setTriangles(m, std::size_t(std::max(4.0f, rest.empty() ? float(s.set.remeshFaces * 2) : number(10000))));
    });
  if (same(head, "SculptOffset"))
    return tool("Offset", [&](const sculpt::TriMesh& m) {
      const float d = rest.empty() ? s.offset : number(0);
      if (d == 0) throw std::runtime_error("give a distance, negative to go inwards");
      return sculpt::offsetSurface(m, d, s.solidResolution);
    });
  // The words after the command: an axis (X, Y, Z) where one is asked for.
  auto axis = [&] { return rest.empty() ? s.mirrorAxis : same(rest, "Y") ? 1 : same(rest, "Z") ? 2 : 0; };
  // Where the plane stands: the middle of the mesh as it was opened, or the world origin.
  auto plane = [&](int a) { return s.set.worldCentre ? float(-(a == 0 ? s.origin.x : a == 1 ? s.origin.y : s.origin.z)) : 0.0f; };
  if (same(head, "SculptThickness"))
    return tool("Thickness", [&](const sculpt::TriMesh& m) {
      sculpt::ThickenOptions o;
      o.thickness = rest.empty() ? s.wall : number(0);
      o.side = sculpt::Side(std::clamp(s.wallSide, 0, 2));
      o.closeRim = s.wallRim, o.resolution = s.solidResolution;
      return sculpt::thicken(m, o);
    });
  if (same(head, "OffsetPart"))
    return tool("Offset the free part", [&](const sculpt::TriMesh& m) {
      const float d = rest.empty() ? s.offset : number(0);
      if (d == 0) throw std::runtime_error("give a distance, negative to go inwards");
      return sculpt::offsetPart(m, d, s.offsetWall);
    });
  if (same(head, "Extract"))
    return tool("Extract", [&](const sculpt::TriMesh& m) {
      sculpt::TriMesh whole = m;
      sculpt::TriMesh made = sculpt::extractMasked(m, rest.empty() ? s.extract : number(0), sculpt::Side::Outside, s.solidResolution);
      int top = 0;
      for (std::size_t f = 0; f < m.t.size(); ++f) top = std::max(top, m.groupAt(f));
      made.group.assign(made.t.size(), std::uint16_t(std::min(top + 1, 65535)));
      whole.mask.clear();
      return sculpt::join({&whole, &made});
    });
  if (same(head, "SculptCut"))
    return tool("Cut", [&](const sculpt::TriMesh& m) {
      const sculpt::Box3 box = sculpt::bounds(m);
      const int a = s.cutAxis;
      return sculpt::planeCut(m, a, box.lo[a] + (box.hi[a] - box.lo[a]) * s.cutAt, s.cutKeepAbove, s.cutCap);
    });
  if (same(head, "DeleteSide"))
    return tool("Delete one side", [&](const sculpt::TriMesh& m) {
      const int a = axis();
      return sculpt::planeCut(m, a, plane(a), s.cutKeepAbove, false);
    });
  if (same(head, "Symmetrize"))
    return tool("Symmetrize", [&](const sculpt::TriMesh& m) {
      const int a = axis();
      return sculpt::symmetrize(m, a, plane(a), s.cutKeepAbove);
    });
  if (same(head, "MirrorAndWeld"))
    return tool("Mirror and weld", [&](const sculpt::TriMesh& m) {
      const int a = axis();
      return sculpt::mirrorWeld(m, a, plane(a));
    });
  if (same(head, "Unweld"))
    return tool("Unweld", [&](const sculpt::TriMesh& m) {
      sculpt::UnweldRules r;
      if (same(rest, "Groups")) r.groups = true;
      else if (same(rest, "Creases")) r.creases = true;
      else r.angle = number(s.unweldAngle);
      sculpt::TriMesh out = m;
      if (!sculpt::unweld(out, r)) throw std::runtime_error("there is nothing to part");
      return out;
    });
  if (same(head, "FillHole")) {
    // FillHole 2 Bulged: the second largest hole.
    const std::size_t space = rest.find(' ');
    const int which = rest.empty() ? std::max(s.holePicked, 0) : std::max(1, std::atoi(rest.c_str())) - 1;
    const std::string how = space == std::string::npos ? "" : rest.substr(space + 1);
    const int fill = how.empty() ? s.holeFill : same(how, "Flat") ? 1 : same(how, "Bulged") ? 2 : 0;
    s.holePicked = -1;
    return tool("Fill the hole", [&](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      if (!sculpt::fillHole(out, std::size_t(which), sculpt::HoleFill(fill), s.bulge)) throw std::runtime_error("there is no such hole");
      return out;
    });
  }
  if (same(head, "SplitToParts")) {
    s.splitOnDone = true;
    sculptFinish(true);
    return true;
  }
  if (same(head, "SculptCapFlat"))
    return tool("Flat caps", [](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::capFlat(out);
      return out;
    });
  if (same(head, "FillMeshHoles"))
    return tool("Close holes", [](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::closeHoles(out);
      return out;
    });
  if (same(head, "Weld"))
    return tool("Weld points", [&](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::weld(out, s.set.weldDistance);
      return out;
    });
  if (same(head, "MeshRepair"))
    return tool("Repair", [&](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::cleanUp(out);
      sculpt::removeSmallParts(out, 20);
      sculpt::closeHoles(out);
      return out;
    });
  if (same(head, "UnifyMeshNormals"))
    return tool("Fix normals", [](const sculpt::TriMesh& m) {
      sculpt::TriMesh out = m;
      sculpt::orient(out);
      return out;
    });
  if (same(head, "Check")) {
    s.note = sculpt::report(s.session->mesh()).text();
    print(s.note);
    return true;
  }
  // Looking around keeps the sculpt open; anything that works on the model ends it first.
  static const char* views[] = {"Zoom", "Pan", "RotateView", "SetView", "SetDisplayMode", "4View", "3View", "MaxViewport", "NamedView",
                                "Grid", "UndoView", "RedoView", "Isometric", "Plan", "Parallel", "Perspective", "ZoomLens", "Camera",
                                "Help", "CommandHistory", "Crosshair", "NextViewport", "PrevViewport", "Options", "Display", "Fullscreen",
                                "ViewCaptureToFile", "ClippingPlane", "EnableClippingPlane", "DisableClippingPlane", "PolygonCount"};
  for (const char* v : views)
    if (same(head, v)) return false;
  sculptFinish(true);
  return false;
}

// ---- the brush -----------------------------------------------------------------------------------

namespace {
struct Ray3 {
  V3 o, d;
};
Ray3 rayAt(const ViewPanel& v, const Vec3& origin, ImVec2 p, std::uint32_t pw, std::uint32_t ph) {
  const auto r = v.cam.rayAt(p.x, p.y, pw, ph);
  const Vec3 o = r.origin - origin, d = r.dir.normalized();
  return {{float(o.x), float(o.y), float(o.z)}, {float(d.x), float(d.y), float(d.z)}};
}
V3 asV3(const Vec3& p) { return {float(p.x), float(p.y), float(p.z)}; }
// Model units for one pixel at a point.
float unitsPerPixel(const ViewPanel& v, const Vec3& origin, const V3& at, std::uint32_t ph) {
  double s = v.cam.mmPerPixel(ph);
  if (v.cam.perspective()) {
    const Vec3 p = origin + Vec3{at.x, at.y, at.z};
    s *= std::max((p - v.cam.eye()).dot(v.cam.forward()), v.cam.distance * 0.02) / v.cam.distance;
  }
  return float(s);
}
// A box (two corners) or a drawn loop, as the session asks for it.
sculpt::ScreenArea areaOf(const ViewPanel& v, const Vec3& origin, const std::vector<ImVec2>& path, bool lasso, bool front, std::uint32_t pw, std::uint32_t ph) {
  sculpt::ScreenArea a;
  if (lasso)
    for (auto& p : path) a.shape.push_back({p.x, p.y});
  else if (!path.empty()) {
    const ImVec2 p = path.front(), q = path.back();
    a.shape = {{p.x, p.y}, {q.x, p.y}, {q.x, q.y}, {p.x, q.y}};
  }
  const render::Camera cam = v.cam;
  a.project = [cam, origin, pw, ph](const V3& q, float& x, float& y) {
    double sx = 0, sy = 0;
    if (!cam.project(origin + Vec3{q.x, q.y, q.z}, pw, ph, sx, sy)) return false;
    x = float(sx), y = float(sy);
    return true;
  };
  a.eye = asV3(cam.eye() - origin), a.view = asV3(-cam.forward()), a.perspective = cam.perspective();
  a.frontOnly = front;
  return a;
}
bool onPlane(const Ray3& r, const V3& point, const V3& normal, V3& hit) {
  const float d = r.d.dot(normal);
  if (std::abs(d) < 1e-6f) return false;
  hit = r.o + r.d * ((point - r.o).dot(normal) / d);
  return true;
}

// ---- the move gizmo: arrows move, rings turn, boxes size; the square in the middle sizes all round
bool gizmoPoint(const ViewPanel& v, const Vec3& origin, const V3& q, std::uint32_t pw, std::uint32_t ph, ImVec2& at) {
  double x = 0, y = 0;
  if (!v.cam.project(origin + Vec3{q.x, q.y, q.z}, pw, ph, x, y)) return false;
  at = {float(x), float(y)};
  return true;
}
V3 unit(int a) { return {a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f}; }
float alongLine(ImVec2 p, ImVec2 a, ImVec2 b) {  // distance of p from the segment a b
  const float dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
  const float t = len2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len2, 0.0f, 1.0f) : 0;
  return std::hypot(p.x - a.x - dx * t, p.y - a.y - dy * t);
}
int gizmoHit(const ViewPanel& v, const SculptState& s, ImVec2 m, std::uint32_t pw, std::uint32_t ph, float reach) {
  ImVec2 c, a, b;
  const V3 at = s.gizmoAt;
  const float L = s.gizmoLength;
  if (!gizmoPoint(v, s.origin, at, pw, ph, c)) return -1;
  if (std::hypot(m.x - c.x, m.y - c.y) < reach) return 9;
  float best = reach;
  int hit = -1;
  for (int i = 0; i < 3; ++i) {
    if (gizmoPoint(v, s.origin, at + unit(i) * (L * 1.28f), pw, ph, a) && std::hypot(m.x - a.x, m.y - a.y) < best) best = std::hypot(m.x - a.x, m.y - a.y), hit = 6 + i;
    if (gizmoPoint(v, s.origin, at + unit(i) * L, pw, ph, a) && alongLine(m, c, a) < best) best = alongLine(m, c, a), hit = i;
    for (int k = 0; k < 48; ++k) {
      const float t0 = float(k) / 48 * 2 * kPiF, t1 = float(k + 1) / 48 * 2 * kPiF;
      const V3 u = unit((i + 1) % 3), w = unit((i + 2) % 3);
      if (gizmoPoint(v, s.origin, at + (u * std::cos(t0) + w * std::sin(t0)) * (L * 0.75f), pw, ph, a) &&
          gizmoPoint(v, s.origin, at + (u * std::cos(t1) + w * std::sin(t1)) * (L * 0.75f), pw, ph, b) && alongLine(m, a, b) < best)
        best = alongLine(m, a, b), hit = 3 + i;
    }
  }
  return hit;
}
// Where along the handle the pointer is: a length on the axis, an angle, or a distance from the middle.
float gizmoValue(const ViewPanel& v, const SculptState& s, int handle, ImVec2 m, std::uint32_t pw, std::uint32_t ph) {
  ImVec2 c;
  if (!gizmoPoint(v, s.origin, s.gizmoAt, pw, ph, c)) return 0;
  if (handle < 3) {  // the point of the axis nearest the ray under the pointer
    const Ray3 ray = rayAt(v, s.origin, m, pw, ph);
    const V3 a = unit(handle), w = s.gizmoAt - ray.o, d = ray.d.normalized();
    const float b = a.dot(d), bottom = 1 - b * b;
    return std::abs(bottom) < 1e-4f ? 0 : (b * d.dot(w) - a.dot(w)) / bottom;
  }
  if (handle < 6) return std::atan2(-(m.y - c.y), m.x - c.x);
  return std::max(std::hypot(m.x - c.x, m.y - c.y), 1.0f);
}
std::array<float, 12> gizmoMatrix(const ViewPanel& v, const SculptState& s, float now) {
  const int h = s.gizmoHandle;
  const V3 c = s.gizmoAt;
  float r[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  V3 move;
  if (h < 3) {
    move = unit(h) * (now - s.gizmoFrom);
  } else if (h < 6) {
    const int a = h - 3, u = (a + 1) % 3, w = (a + 2) % 3;
    const float t = (now - s.gizmoFrom) * (unit(a).dot(asV3(v.cam.forward())) < 0 ? 1.0f : -1.0f);
    r[u * 3 + u] = std::cos(t), r[u * 3 + w] = -std::sin(t), r[w * 3 + u] = std::sin(t), r[w * 3 + w] = std::cos(t);
  } else {
    const float k = now / std::max(s.gizmoFrom, 1.0f);
    for (int i = 0; i < 3; ++i)
      if (h == 9 || h - 6 == i) r[i * 4] = k;
  }
  const V3 moved{r[0] * c.x + r[1] * c.y + r[2] * c.z, r[3] * c.x + r[4] * c.y + r[5] * c.z, r[6] * c.x + r[7] * c.y + r[8] * c.z};
  const V3 t = c - moved + move;
  return {r[0], r[1], r[2], t.x, r[3], r[4], r[5], t.y, r[6], r[7], r[8], t.z};
}
}  // namespace

void App::sculptStamp(ViewPanel& v, ImVec2 at, std::uint32_t pw, std::uint32_t ph) {
  SculptState& s = *sculpt_;
  SculptStroke& k = s.stroke;
  const Ray3 ray = rayAt(v, s.origin, at, pw, ph);
  sculpt::Dab d;
  d.view = -ray.d;
  d.up = asV3(v.cam.up());
  if (penState().pen) {
    const float press = penStrength(k.pen.from, s.set.penSoftness);
    // Snake Hook goes where the pen goes, so there a lighter press pulls a thinner horn instead.
    if (s.set.pressureIntensity && k.brush == Brush::SnakeHook) d.radiusScale = 0.35f + 0.65f * press;
    else if (s.set.pressureIntensity) d.strength = press;
    if (s.set.pressureSize) d.radiusScale *= 0.3f + 0.7f * press;
  }
  const ImVec2 step{at.x - k.last.x, at.y - k.last.y};
  if (s.set.turnAlpha && (step.x != 0 || step.y != 0)) d.angle = std::atan2(-step.x, -step.y);
  if (k.brush == Brush::SnakeHook || k.brush == Brush::Nudge) {
    // Followed on a plane through where the stroke began, so that it can leave the surface.
    V3 now;
    if (!onPlane(ray, k.anchor, k.planeNormal, now)) return;
    d.drag = now - k.previous;
    if (k.brush == Brush::SnakeHook) {
      d.centre = k.previous;
      k.previous = now;
    } else {
      sculpt::Hit h;
      k.previous = now;
      if (!s.session->raycast(ray.o, ray.d, h)) return;
      d.centre = h.point;
    }
    s.session->dab(d);
    ++k.dabs;
    return;
  }
  sculpt::Hit h;
  if (!s.session->raycast(ray.o, ray.d, h)) return;
  d.centre = h.point;
  // Draw Size is in pixels: farther away, the same circle covers more of the model.
  d.radiusScale *= std::clamp(unitsPerPixel(v, s.origin, h.point, ph) * k.screenRadius / k.radius, 0.2f, 5.0f);
  if (s.set.stroke == StrokeKind::Spray) {
    std::uniform_real_distribution<float> u(-1, 1);
    const V3 right = asV3(v.cam.right()), up = asV3(v.cam.up());
    sculpt::Hit j;
    const V3 to = h.point + (right * u(s.random) + up * u(s.random)) * (k.radius * 0.8f);
    if (s.session->raycast(ray.o, (to - ray.o).normalized(), j)) d.centre = j.point;
    d.radiusScale *= 0.35f + 0.35f * (u(s.random) + 1);
    d.angle = u(s.random) * kPiF;
  } else if (s.set.spin) {
    d.angle = std::uniform_real_distribution<float>(-kPiF, kPiF)(s.random);
  }
  s.session->dab(d);
  ++k.dabs;
}

bool App::sculptInput(ViewPanel& v, int index, bool hovered, double mx, double my, std::uint32_t pw, std::uint32_t ph, float scale) {
  if (!sculpting()) return false;
  SculptState& s = *sculpt_;
  SculptStroke& k = s.stroke;
  ImGuiIO& io = ImGui::GetIO();
  const ImVec2 m{float(mx), float(my)};
  if (hovered) s.cursorView = index, s.cursor = m;
  else if (s.cursorView == index && !(k.on && k.view == index)) s.cursorView = -1;
  if (hovered && !io.WantTextInput) {
    if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) s.set.size = std::max(1.0f, s.set.size / 1.2f);
    if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) s.set.size = std::min(1000.0f, s.set.size * 1.2f);
  }
  const float screenRadius = s.set.size * uiPx() * scale;

  if (s.adjust && s.cursorView == index) {  // F or Shift+F: drag sideways; a click keeps it, Esc puts it back
    const float dx = (io.MousePos.x - s.adjustFrom.x) / uiPx();
    float& strength = s.set.intensity[int(s.set.brush)];
    if (s.adjust == 1) s.set.size = std::clamp(s.adjustWas + dx, 1.0f, 1000.0f);
    else strength = std::clamp(s.adjustWas + dx / 300, 0.0f, 1.0f);
    s.adjustMoved = s.adjustMoved || std::abs(dx) > 3;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      (s.adjust == 1 ? s.set.size : strength) = s.adjustWas;
      s.adjust = 0;
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || (s.adjustMoved && !ImGui::IsKeyDown(ImGuiKey_F))) {
      s.adjust = 0;
    }
    return true;
  }

  if (s.gizmoHandle >= 0 && k.view == index) {
    const float now = gizmoValue(v, s, s.gizmoHandle, m, pw, ph);
    s.session->transform(gizmoMatrix(v, s, now));
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      s.session->endTransform();
      s.gizmoHandle = -1, s.gizmoSeen = std::size_t(-1);
      k = {};
    }
    return true;
  }

  if (k.on && k.view == index && k.area) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (m.x != k.last.x || m.y != k.last.y) {
        k.last = m;
        if (s.set.lasso && (k.path.size() < 2 || std::hypot(m.x - k.path.back().x, m.y - k.path.back().y) > 4)) k.path.push_back(m);
        else if (!s.set.lasso) k.path.resize(1), k.path.push_back(m);
      }
      return true;
    }
    float far = 0;
    for (auto& p : k.path) far = std::max(far, std::hypot(p.x - k.start.x, p.y - k.start.y));
    const bool drawn = far > 4 && k.path.size() > (s.set.lasso ? 2u : 1u);
    const sculpt::ScreenArea area = areaOf(v, s.origin, k.path, s.set.lasso, s.set.selectFront, pw, ph);
    if (k.area == 1) {
      if (drawn) s.session->maskArea(area, io.KeyAlt ? 0.0f : 1.0f);
      else s.session->fillMask(0);
    } else if (drawn) {
      // Round nothing at all: what is shown and what is hidden change places.
      if (!s.session->shownInArea(area)) s.session->invertVisible();
      else s.session->hideArea(area, io.KeyAlt);
    } else {
      // A click: on a face, only its polygroup stays (again: the others come back without it); beside, all.
      const Ray3 ray = rayAt(v, s.origin, m, pw, ph);
      sculpt::Hit h;
      if (!s.session->raycast(ray.o, ray.d, h)) s.session->showAll();
      else if (!s.session->hideGroup(s.session->groupOf(h.face), !io.KeyAlt)) s.session->invertVisible();
    }
    k = {};
    return true;
  }

  if (k.on && k.view == index && k.guide) {
    const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (down && std::hypot(m.x - k.last.x, m.y - k.last.y) > 5 * uiPx() * scale) {
      k.last = m;
      const Ray3 ray = rayAt(v, s.origin, m, pw, ph);
      sculpt::Hit h;
      if (s.session->raycast(ray.o, ray.d, h)) s.guides.back().push_back({h.point, h.normal});
    }
    if (!down) {
      if (s.guides.back().size() < 2) s.guides.pop_back();
      k = {};
    }
    return true;
  }

  if (k.on && k.view == index) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (!k.orbit) {
        if (s.set.stroke == StrokeKind::DragRect && !sculpt::grabs(k.brush) && k.brush != Brush::SnakeHook && !k.applied) sculptStamp(v, k.start, pw, ph);
        s.session->endStroke();
      }
      k = {};
      return true;
    }
    if (k.orbit) {
      const ImVec2 d = io.MouseDelta;
      if (!v.locked && (d.x != 0 || d.y != 0)) {
        if (v.cam.kind == render::ViewKind::Perspective) v.cam.orbit(d.x, d.y);
        else v.cam.pan(d.x * scale, d.y * scale, ph);
      }
      return true;
    }
    if (sculpt::grabs(k.brush)) {
      if (m.x != k.last.x || m.y != k.last.y) {
        const Ray3 ray = rayAt(v, s.origin, m, pw, ph);
        V3 now;
        if (onPlane(ray, k.anchor, k.planeNormal, now)) {
          sculpt::Dab d;
          d.centre = k.anchor, d.view = -ray.d, d.up = asV3(v.cam.up()), d.drag = now - k.anchor;
          // As far as the hardest press so far: what was pulled does not go back as the pen lifts.
          if (penState().pen && s.set.pressureIntensity) k.pen.read(penState().pressure), d.strength = penStrength(k.pen.most, s.set.penSoftness);
          s.session->dab(d);
        }
        k.last = m;
      }
      return true;
    }
    if (s.set.stroke == StrokeKind::DragRect && k.brush != Brush::SnakeHook) {
      // One stamp, sized by how far the mouse is from where it was put down.
      if (m.x == k.last.x && m.y == k.last.y) return true;
      k.last = m;
      const float d = std::hypot(m.x - k.start.x, m.y - k.start.y);
      if (d < 3) return true;
      if (k.applied) s.session->undo();
      const int b = int(k.brush);
      sculpt::BrushSettings bs;
      const Ray3 ray = rayAt(v, s.origin, k.start, pw, ph);
      sculpt::Hit h;
      if (!s.session->raycast(ray.o, ray.d, h)) return true;
      bs.brush = k.brush, bs.radius = d * unitsPerPixel(v, s.origin, h.point, ph);
      bs.intensity = std::min(1.0f, s.set.intensity[b] * 3), bs.focalShift = s.set.focal[b];
      bs.subtract = s.set.subtract != io.KeyAlt, bs.frontOnly = s.set.frontOnly, bs.alpha = s.alphaAt(s.set.alpha[b]);
      bs.feel = s.set.feel[b];
      bs.wrap = s.set.wrap, bs.gap = s.set.wrapGap;
      sculpt::Symmetry sym{s.set.symX, s.set.symY, s.set.symZ, s.set.radial, s.set.radialAxis, {}};
      if (s.set.worldCentre) sym.centre = asV3(Vec3{} - s.origin);
      const std::size_t depth = s.session->undoDepth();
      s.session->beginStroke(bs, sym, {});
      sculpt::Dab dab;
      dab.centre = h.point, dab.view = -ray.d, dab.up = asV3(v.cam.up());
      // The stamp's top follows the drag, so that a detail can be turned as it is placed.
      dab.angle = std::atan2(-(m.x - k.start.x), -(m.y - k.start.y));
      s.session->dab(dab);
      s.session->endStroke();
      k.applied = s.session->undoDepth() > depth;  // a stamp that moved nothing left no step to take back
      return true;
    }
    // Dots and spray: stamps a set way apart along the path.
    ImVec2 to = m;
    if (s.set.lazy) {
      const float dx = m.x - k.lazy.x, dy = m.y - k.lazy.y, len = std::hypot(dx, dy), slack = s.set.lazyRadius * uiPx() * scale;
      if (len > slack) k.lazy.x += dx * (len - slack) / len, k.lazy.y += dy * (len - slack) / len;
      to = k.lazy;
    }
    const float gap = std::max(1.0f, s.set.spacing * k.screenRadius);
    k.pen.read(penState().pressure);
    for (int n = 0; n < 48; ++n) {
      const float dx = to.x - k.last.x, dy = to.y - k.last.y, len = std::hypot(dx, dy);
      if (len < gap) break;
      const ImVec2 at{k.last.x + dx * gap / len, k.last.y + dy * gap / len};
      k.pen.step(gap / len);
      sculptStamp(v, at, pw, ph);
      k.last = at;
    }
    return true;
  }

  if (!hovered || k.on || !ImGui::IsMouseClicked(ImGuiMouseButton_Left) || zoomWindow_) return false;
  activeView_ = index;
  if (s.pickGroups) {
    const Ray3 ray = rayAt(v, s.origin, m, pw, ph);
    if (sculpt::Hit h; s.session->raycast(ray.o, ray.d, h)) {
      const int g = s.session->groupOf(h.face);
      if (!s.ticked.erase(g)) s.ticked.insert(g);
      return true;
    }
  }
  if (s.pickHole) {  // the hole whose rim is nearest the click
    float best = 40 * uiPx() * scale;
    s.holePicked = -1;
    const sculpt::TriMesh mesh = s.session->mesh();
    for (std::size_t i = 0; i < s.holes.size(); ++i)
      for (int p : s.holes[i].rim) {
        double x = 0, y = 0;
        if (std::size_t(p) >= mesh.v.size()) continue;
        const V3 q = mesh.v[std::size_t(p)];
        if (!v.cam.project(s.origin + Vec3{q.x, q.y, q.z}, pw, ph, x, y)) continue;
        if (const float d = std::hypot(float(x) - m.x, float(y) - m.y); d < best) best = d, s.holePicked = int(i);
      }
    s.pickHole = false;
    if (s.holePicked < 0) print("No hole there");
    return true;
  }
  if (s.gizmo && !io.KeyCtrl) {
    if (const int h = gizmoHit(v, s, m, pw, ph, 9 * uiPx() * scale); h >= 0 && s.session->beginTransform()) {
      s.gizmoHandle = h;
      s.gizmoFrom = gizmoValue(v, s, h, m, pw, ph);
      k = {};
      k.view = index;
      return true;
    }
  }
  const PenState& pen = penState();
  const Ray3 ray = rayAt(v, s.origin, m, pw, ph);
  sculpt::Hit h;
  const bool hit = s.session->raycast(ray.o, ray.d, h);
  k = {};
  k.on = true, k.view = index, k.start = k.last = k.lazy = m;
  k.pen.begin(pen.pressure);
  // Ctrl+Shift draws round what is to be shown (Alt: hidden); Ctrl from beside the mesh, round what is to be masked.
  if (!pen.touch && io.KeyCtrl && (io.KeyShift || !hit)) {
    k.area = io.KeyShift ? 2 : 1;
    k.path = {m};
    return true;
  }
  if (pen.touch || !hit) {  // a finger turns the view; so does a drag that starts beside the mesh
    k.orbit = true;
    return true;
  }
  if (s.drawGuides) {
    k.guide = true;
    s.guides.push_back({{h.point, h.normal}});
    return true;
  }
  Brush b = s.set.brush;
  if (io.KeyShift || pen.eraser) b = Brush::Smooth;
  if (io.KeyCtrl) b = Brush::Mask;
  const int i = int(b);
  k.brush = b;
  k.screenRadius = screenRadius;
  k.radius = screenRadius * unitsPerPixel(v, s.origin, h.point, ph);
  k.anchor = k.previous = h.point;
  k.planeNormal = -ray.d;
  if (s.set.stroke == StrokeKind::DragRect && !sculpt::grabs(b) && b != Brush::SnakeHook && b != Brush::Smooth && b != Brush::Mask) return true;
  sculpt::BrushSettings bs;
  bs.brush = b, bs.radius = k.radius, bs.intensity = s.set.intensity[i], bs.focalShift = s.set.focal[i];
  bs.subtract = s.set.subtract != io.KeyAlt;
  if (b == Brush::Smooth) bs.subtract = false;
  if (b == Brush::Mask) bs.subtract = io.KeyAlt;
  bs.frontOnly = s.set.frontOnly;
  bs.alpha = b == Brush::Smooth ? nullptr : s.alphaAt(s.set.alpha[i]);
  bs.feel = s.set.feel[i];
  bs.wrap = s.set.wrap, bs.gap = s.set.wrapGap, bs.group = s.paintGroup;
  sculpt::Symmetry sym{s.set.symX, s.set.symY, s.set.symZ, s.set.radial, s.set.radialAxis, {}};
  if (s.set.worldCentre) sym.centre = asV3(Vec3{} - s.origin);
  sculpt::Detail det;
  det.on = s.set.dyntopo;
  det.edge = k.radius / (2.0f + 2.0f * float(std::clamp(s.set.detail, 1, 10)));
  s.session->beginStroke(bs, sym, det);
  if (sculpt::grabs(b)) {
    sculpt::Dab d;
    d.centre = h.point, d.view = -ray.d, d.up = asV3(v.cam.up());
    s.session->dab(d);
  } else if (b != Brush::SnakeHook && b != Brush::Nudge) {
    sculptStamp(v, m, pw, ph);
  }
  return true;
}

void App::sculptShow(ViewPanel& v, int index) {
  if (!sculpting() || !modelView(index)) {
    v.opt.live = nullptr, v.opt.liveVersion = 0;
    return;
  }
  SculptState& s = *sculpt_;
  s.layer->clay = s.set.clay;
  s.layer->wire = s.set.polyframe;
  s.layer->flat = s.set.faceted;
  s.layer->groups = s.set.groupColours;
  v.opt.live = s.layer.get();
  v.opt.liveVersion = s.layer->version();
}

// ---- over the view -------------------------------------------------------------------------------

void App::sculptOverlay(ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, ImVec2 size, float scale) {
  if (!sculpting() || !modelView(index)) return;
  SculptState& s = *sculpt_;
  SculptSettings& set = s.set;
  ImGuiIO& io = ImGui::GetIO();
  const float u = uiPx();
  if (s.cursorView == index && s.adjust) {
    const ImVec2 c = s.adjustFrom;
    const float r = set.size * u, strength = set.intensity[int(set.brush)];
    dl->AddCircle(c, r, IM_COL32(235, 130, 30, 230), 64, 1.5f * u);
    if (s.adjust == 2) dl->AddCircleFilled(c, r * strength, IM_COL32(235, 130, 30, 70), 64);
    char text[32];
    std::snprintf(text, sizeof text, s.adjust == 1 ? "Size %.0f" : "Strength %.0f", s.adjust == 1 ? set.size : strength * 100);
    dl->AddText({c.x - ImGui::CalcTextSize(text).x / 2, c.y - ImGui::GetFontSize() / 2}, IM_COL32(20, 20, 20, 255), text);
  } else if (s.cursorView == index) {
    const ImVec2 c{p0.x + s.cursor.x / scale, p0.y + s.cursor.y / scale};
    const float r = set.size * u;
    const Brush b = io.KeyCtrl ? Brush::Mask : io.KeyShift ? Brush::Smooth : set.brush;
    const bool sub = set.subtract != io.KeyAlt;
    const ImU32 col = b == Brush::Mask ? IM_COL32(90, 140, 255, 230) : b == Brush::Smooth ? IM_COL32(90, 200, 120, 230) : sub ? IM_COL32(80, 200, 220, 230) : IM_COL32(235, 130, 30, 230);
    dl->AddCircle(c, r, col, 64, 1.5f * u);
    const float focal = set.focal[int(b)];
    dl->AddCircle(c, r * (focal < 0 ? 0.5f + 0.45f * -focal / 100 : 0.5f * (1 - focal / 110)), (col & 0x00ffffff) | 0x70000000, 48, u);
    dl->AddCircleFilled(c, 2 * u, col);
    if (set.lazy && s.stroke.on && !s.stroke.orbit) {
      const ImVec2 l{p0.x + s.stroke.lazy.x / scale, p0.y + s.stroke.lazy.y / scale};
      dl->AddLine(l, c, col, u);
    }
  }
  if (s.gizmo) {
    const std::size_t seen_ = s.session->undoDepth() * 100003 + s.session->redoDepth();
    if (s.gizmoHandle < 0 && s.gizmoSeen != seen_) s.gizmoAt = s.session->freeCentre(), s.gizmoSeen = seen_;
    const std::uint32_t pw = std::uint32_t(size.x * scale), ph = std::uint32_t(size.y * scale);
    V3 at = s.gizmoAt;
    if (s.gizmoHandle >= 0 && s.gizmoHandle < 3) at += unit(s.gizmoHandle) * (gizmoValue(v, s, s.gizmoHandle, s.cursor, pw, ph) - s.gizmoFrom);
    if (s.gizmoHandle < 0) s.gizmoLength = unitsPerPixel(v, s.origin, at, ph) * 90 * u * scale;
    const float L = s.gizmoLength;
    ImVec2 c;
    auto place = [&](const V3& q, ImVec2& out) {
      if (!gizmoPoint(v, s.origin, q, pw, ph, out)) return false;
      out = {p0.x + out.x / scale, p0.y + out.y / scale};
      return true;
    };
    if (place(at, c)) {
      static const ImU32 colour[] = {IM_COL32(225, 70, 60, 255), IM_COL32(80, 180, 70, 255), IM_COL32(70, 120, 235, 255)};
      for (int i = 0; i < 3; ++i) {
        const V3 e = unit(i), a1 = unit((i + 1) % 3), a2 = unit((i + 2) % 3);
        ImVec2 ring[49], tip, box;
        int n = 0;
        for (int k = 0; k <= 48; ++k) {
          const float t = float(k) / 48 * 2 * kPiF;
          if (place(at + (a1 * std::cos(t) + a2 * std::sin(t)) * (L * 0.75f), ring[n])) ++n;
        }
        const bool on = s.gizmoHandle % 3 == i && s.gizmoHandle >= 0 && s.gizmoHandle < 9;
        dl->AddPolyline(ring, n, colour[i], 0, (on && s.gizmoHandle / 3 == 1 ? 3.0f : 1.5f) * u);
        if (place(at + e * L, tip)) dl->AddLine(c, tip, colour[i], 3 * u), dl->AddCircleFilled(tip, 6 * u, colour[i]);
        if (place(at + e * (L * 1.28f), box)) dl->AddRectFilled({box.x - 5 * u, box.y - 5 * u}, {box.x + 5 * u, box.y + 5 * u}, colour[i]);
      }
      dl->AddRectFilled({c.x - 6 * u, c.y - 6 * u}, {c.x + 6 * u, c.y + 6 * u}, IM_COL32(240, 240, 240, 255));
      dl->AddRect({c.x - 6 * u, c.y - 6 * u}, {c.x + 6 * u, c.y + 6 * u}, IM_COL32(40, 40, 40, 255));
    }
  }
  // The plane a cut would be made with, and the rims of holes, when asked for.
  auto seen = [&](const V3& q, ImVec2& at) {
    double sx = 0, sy = 0;
    if (!v.cam.project(s.origin + Vec3{q.x, q.y, q.z}, std::uint32_t(size.x * scale), std::uint32_t(size.y * scale), sx, sy)) return false;
    at = {p0.x + float(sx) / scale, p0.y + float(sy) / scale};
    return true;
  };
  if (s.planeShown > 0) {
    const sculpt::Box3 box = s.session->box();
    const int a = s.cutAxis, a1 = (a + 1) % 3, a2 = (a + 2) % 3;
    ImVec2 c[4];
    bool all = true;
    for (int k = 0; k < 4; ++k) {
      V3 q;
      q[a] = box.lo[a] + (box.hi[a] - box.lo[a]) * s.cutAt;
      q[a1] = (k == 1 || k == 2) ? box.hi[a1] : box.lo[a1];
      q[a2] = k >= 2 ? box.hi[a2] : box.lo[a2];
      all = seen(q, c[k]) && all;
    }
    if (all) {
      dl->AddQuadFilled(c[0], c[1], c[2], c[3], IM_COL32(60, 140, 240, 40));
      dl->AddQuad(c[0], c[1], c[2], c[3], IM_COL32(40, 110, 220, 220), 1.5f * u);
    }
  }
  for (auto& line : s.guides)
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
      ImVec2 a, b;
      const Vec3 q = s.origin + Vec3{line[i].first.x, line[i].first.y, line[i].first.z};
      const bool away = line[i].second.dot(asV3(v.cam.kind == render::ViewKind::Perspective ? q - v.cam.eye() : v.cam.forward())) > 0;
      if (seen(line[i].first, a) && seen(line[i + 1].first, b)) dl->AddLine(a, b, away ? IM_COL32(200, 60, 200, 50) : IM_COL32(200, 60, 200, 255), 2.5f * u);
    }
  if (s.holePicked >= 0 && s.holePicked < int(s.holes.size()) && s.holesOf == s.layer->version()) {
    const sculpt::Hole& h = s.holes[std::size_t(s.holePicked)];
    for (std::size_t i = 0; i < h.rim.size() && i < s.pickedRim.size(); ++i) {
      ImVec2 a, b;
      if (seen(s.pickedRim[i], a) && seen(s.pickedRim[(i + 1) % s.pickedRim.size()], b)) dl->AddLine(a, b, IM_COL32(245, 140, 20, 255), 4 * u);
    }
  }
  if (s.showHoles) {
    const std::uint64_t version = s.layer->version();
    if (s.rimsOf != version && !s.stroke.on) {
      s.rimsOf = version;
      s.rims.clear();
      const sculpt::TriMesh m = s.session->mesh();
      for (auto& loop : sculpt::boundaryLoops(m))
        for (std::size_t i = 0; i < loop.size(); ++i) s.rims.push_back({m.v[std::size_t(loop[i])], m.v[std::size_t(loop[(i + 1) % loop.size()])]});
    }
    for (std::size_t i = 0; i < s.rims.size() && i < 20000; ++i) {
      ImVec2 a, b;
      if (seen(s.rims[i].first, a) && seen(s.rims[i].second, b)) dl->AddLine(a, b, IM_COL32(40, 230, 90, 255), 2.5f * u);
    }
  }
  if (s.stroke.on && s.stroke.area && s.stroke.view == index && s.stroke.path.size() > 1) {
    auto at = [&](ImVec2 p) { return ImVec2{p0.x + p.x / scale, p0.y + p.y / scale}; };
    const bool away = s.stroke.area == 2 && io.KeyAlt;
    if (!set.lasso) drawPickBox(dl, at(s.stroke.path.front()), at(s.stroke.path.back()), away, u);
    else
      for (std::size_t i = 0; i < s.stroke.path.size(); ++i)
        dl->AddLine(at(s.stroke.path[i]), at(s.stroke.path[(i + 1) % s.stroke.path.size()]), away ? IM_COL32(20, 150, 50, 255) : IM_COL32(40, 100, 235, 255), 1.5f * u);
  }
  if (index == activeView_) sculptTray(v, p0, size);
}

// ---- the panel -----------------------------------------------------------------------------------

namespace {
// The slider handles are drawn faint so that the value written over them stays readable.
struct FaintGrab {
  FaintGrab() {
    ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab);
    c.w *= 0.35f;
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, c);
  }
  ~FaintGrab() { ImGui::PopStyleColor(); }
};
}  // namespace

// The polygroups: what strokes do about them, and each with its colour, name and size.
void App::sculptGroupList(float width) {
  SculptState& s = *sculpt_;
  SculptSettings& set = s.set;
  const float u = uiPx(), half = (width - ImGui::GetStyle().ItemSpacing.x) / 2;
  auto run = [&](const std::string& line) { sculptIntercept(line); };
  auto tip = [](const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", text);
  };
  if (const std::uint64_t version = s.layer->version(); s.groupsOf != version && !s.stroke.on) {
    s.groupsOf = version, s.groups = s.session->groups();
    std::erase_if(s.ticked, [&](int g) { return std::none_of(s.groups.begin(), s.groups.end(), [&](auto& i) { return i.group == g; }); });
  }
  bool wrap = set.wrap;
  if (ImGui::Checkbox("Wrap round the other groups", &wrap)) run("WrapGroups");
  tip("A stroke works on the polygroup it begins on. It cannot pass through the others: it closes round them.");
  if (set.wrap) {
    const float most = std::max(s.session->box().diagonal(), 1e-6f) * 0.05f;
    ImGui::SetNextItemWidth(width);
    ImGui::DragFloat("##gap", &set.wrapGap, most * 0.002f, 0, most, set.wrapGap > 0 ? "Gap %.3f" : "Gap: as small as the faces allow", ImGuiSliderFlags_AlwaysClamp);
    tip("How much room is left between the pieces");
  }
  ImGui::Checkbox("Show their colours", &set.groupColours);

  const float line = ImGui::GetFrameHeightWithSpacing();
  const float high = line * float(std::clamp<std::size_t>(s.groups.size(), 1, 8)) + ImGui::GetStyle().WindowPadding.y * 2;
  if (ImGui::BeginChild("groups", {width, high}, ImGuiChildFlags_Borders)) {
    ImGuiListClipper clip;
    clip.Begin(int(s.groups.size()), line);
    int hide = -1, show = -1;
    while (clip.Step())
      for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
        const sculpt::GroupInfo& g = s.groups[std::size_t(i)];
        ImGui::PushID(g.group);
        bool on = s.ticked.count(g.group) > 0;
        if (ImGui::Checkbox("##tick", &on)) on ? void(s.ticked.insert(g.group)) : void(s.ticked.erase(g.group));
        tip("Tick two or more to merge them");
        ImGui::SameLine();
        const auto c = sculpt::groupColour(g.group);
        const float side = ImGui::GetFrameHeight();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##paint", {side, side}) && g.group) run("GroupPaint " + std::to_string(g.group));
        tip(g.group ? "Paint more faces into this group" : "Faces in no group");
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled({at.x + 3 * u, at.y + 3 * u}, {at.x + side - 3 * u, at.y + side - 3 * u}, ImGui::GetColorU32(ImVec4(c[0], c[1], c[2], 1)), 3 * u);
        if (g.group && s.paintGroup == g.group && set.brush == Brush::PaintGroup) dl->AddRect({at.x + u, at.y + u}, {at.x + side - u, at.y + side - u}, IM_COL32(217, 115, 26, 255), 4 * u, 0, 2 * u);
        ImGui::SameLine();
        const float eye = ImGui::CalcTextSize("Show").x + ImGui::GetStyle().FramePadding.x * 2, right = ImGui::GetContentRegionMax().x - eye;
        const std::string name = !g.name.empty() ? g.name : g.group ? "Group " + std::to_string(g.group) : "No group";
        if (s.renaming == g.group) {
          ImGui::SetNextItemWidth(right - ImGui::GetCursorPosX() - 4 * u);
          if (s.renameStarts) ImGui::SetKeyboardFocusHere(), s.renameStarts = false;
          const bool done = ImGui::InputText("##name", s.groupName, sizeof s.groupName, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
          if (done || ImGui::IsItemDeactivated()) {
            if (done || ImGui::IsItemDeactivatedAfterEdit()) s.session->nameGroup(g.group, s.groupName), s.groupsOf = 0;
            s.renaming = -1;
          }
        } else {
          const std::string text = name + "  " + (g.faces ? thousands(g.faces) : "empty");
          ImGui::AlignTextToFramePadding();
          if (ImGui::Selectable((text + "##row").c_str(), false, ImGuiSelectableFlags_AllowDoubleClick, {right - ImGui::GetCursorPosX() - 4 * u, 0}) && g.group &&
              ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            s.renaming = g.group, s.renameStarts = true;
            std::snprintf(s.groupName, sizeof s.groupName, "%s", g.name.c_str());
          }
          tip(g.group ? "Double click to name it. The number is how many triangles it has." : "Triangles in no polygroup");
        }
        ImGui::SameLine(right);
        if (g.faces && ImGui::Button(g.shown ? "Hide" : "Show", {eye, 0})) (g.shown ? hide : show) = g.group;
        ImGui::PopID();
      }
    if (hide >= 0) run("GroupHide " + std::to_string(hide));
    if (show >= 0) run("GroupShow " + std::to_string(show));
  }
  ImGui::EndChild();

  ImGui::SetNextItemWidth(half);
  const bool enter = ImGui::InputTextWithHint("##newgroup", "New name", s.newGroupName, sizeof s.newGroupName, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  if (ImGui::Button("Add and paint", {half, 0}) || enter) run(std::string("GroupNew ") + s.newGroupName), s.newGroupName[0] = 0;
  tip("Makes a polygroup and paints it with the PaintGroup brush");
  if (s.paintGroup && set.brush == Brush::PaintGroup) {
    if (ImGui::Button("Stop painting this group", {width, 0})) s.paintGroup = 0, set.brush = Brush::Standard;
  }
  // The largest of the ticked ones keeps its colour and name.
  std::string merge = "GroupMerge", others;
  std::size_t most = 0;
  int into = 0;
  for (auto& g : s.groups)
    if (g.group && s.ticked.count(g.group) && (!into || g.faces > most)) into = g.group, most = g.faces;
  for (int g : s.ticked)
    if (g != into) others += " " + std::to_string(g);
  ImGui::BeginDisabled(!into || others.empty());
  if (ImGui::Button("Merge ticked", {half, 0})) run(merge + " " + std::to_string(into) + others);
  ImGui::EndDisabled();
  tip("Makes one polygroup of them. The largest keeps its name and colour.");
  ImGui::SameLine();
  if (ImGui::Button(s.pickGroups ? "Stop picking" : "Tick in the view", {half, 0})) s.pickGroups = !s.pickGroups, set.groupColours = set.groupColours || s.pickGroups;
  tip("Click pieces in the view to tick their groups");
  ImGui::BeginDisabled(s.ticked.size() != 1 || !into);
  if (ImGui::Button("Lift the ticked one clear", {width, 0})) run("GroupLift " + std::to_string(into));
  ImGui::EndDisabled();
  tip("Where it already sinks into other pieces, it is raised to rest on them");
}

void App::sculptPanel() {
  SculptState& s = sculptState();
  SculptSettings& set = s.set;
  const float u = uiPx(), width = ImGui::GetContentRegionAvail().x;
  const float half = (width - ImGui::GetStyle().ItemSpacing.x) / 2;
  if (!s.active()) {
    ImGui::TextWrapped("Select a mesh and press Sculpt. DynaMesh, ZRemesher and Decimation are also on the Sculpt tab and can be typed.");
    if (ImGui::Button("Sculpt the selected mesh", {width, 0})) sculptStart();
    return;
  }
  FaintGrab faint;
  ImGui::Text("%s triangles, %s points", thousands(s.session->triangles()).c_str(), thousands(s.session->points()).c_str());
  if (!(set.newScreen && named_ && sculptTab_)) {  // else they are in the ribbon
    if (ImGui::Button("Done, keep it", {half, 0})) return sculptFinish(true);
    ImGui::SameLine();
    if (ImGui::Button("Discard", {half, 0})) ImGui::OpenPopup("discard");
    if (ImGui::BeginPopup("discard")) {
      ImGui::TextUnformatted("Throw away this sculpting?");
      if (ImGui::Button("Discard it")) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return sculptFinish(false);
      }
      ImGui::EndPopup();
    }
    if (ImGui::Button("Undo", {half, 0})) s.session->undo();
    ImGui::SameLine();
    if (ImGui::Button("Redo", {half, 0})) s.session->redo();
  }
  if (!s.note.empty()) ImGui::TextWrapped("%s", s.note.c_str());

  auto run = [&](const char* line) { sculptIntercept(line); };
  const int b = int(set.brush);
  const sculpt::Box3 box = s.session->box();
  const float diagonal = std::max(box.diagonal(), 1e-6f);
  auto pair = [&](const char* one, const char* first, const char* tip1, const char* two, const char* second, const char* tip2) {
    if (ImGui::Button(one, {half, 0})) run(first);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip1);
    if (!two) return;
    ImGui::SameLine();
    if (ImGui::Button(two, {half, 0})) run(second);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip2);
  };

  auto secSubdivisionBody = [&] {
    // Levels, as ZBrush's SDiv: large forms below, detail above.
    if (const int levels = s.session->levels(); levels > 1) {
      int level = s.session->level();
      ImGui::SetNextItemWidth(width);
      if (ImGui::SliderInt("##sdiv", &level, 1, levels, ("SDiv level %d of " + std::to_string(levels)).c_str())) run(("SDivLevel " + std::to_string(level)).c_str());
      if (ImGui::Button("Lower", {half, 0})) run("SDivLower");
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Shift+D over the view");
      ImGui::SameLine();
      if (ImGui::Button("Higher", {half, 0})) run("SDivHigher");
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("D over the view");
      if (ImGui::Button("Delete lower", {half, 0})) run("SDivDeleteLower");
      ImGui::SameLine();
      if (ImGui::Button("Delete higher", {half, 0})) run("SDivDeleteHigher");
    }
    if (ImGui::Button("Divide, four times the triangles (Ctrl+D)", {width, 0})) run("DivideMesh");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Adds a finer level. The coarser ones stay, and detail follows when they are changed.");
    if (s.polycount <= 0) s.polycount = int(std::min<std::size_t>(s.session->triangles() * 2, 20000000));
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##count", &s.polycount, 1000, 20000000, "%d triangles", ImGuiSliderFlags_Logarithmic);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Ctrl+click to type a number");
    if (ImGui::Button("Set triangle count", {width, 0})) run(("Polycount " + std::to_string(s.polycount)).c_str());
  };
  auto secDynameshBody = [&] {
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##res", &set.dynaResolution, 16, sculpt::kMaxResolution, "Resolution %d", ImGuiSliderFlags_Logarithmic);
    {  // what it would come to, from the surface's area as it was when the mesh last changed
      const std::uint64_t version = s.layer->version();
      if (s.areaOf != version && !s.stroke.on) s.areaOf = version, s.area = s.session->surfaceArea();
      const sculpt::V3 z = box.size();
      const double cell = double(std::max({z.x, z.y, z.z, 1e-6f})) / set.dynaResolution, about = s.area / (cell * cell) * 3;
      ImGui::TextDisabled(about > double(sculpt::kMaxTriangles) ? "About %s triangles: too many" : "About %s triangles", thousands(std::size_t(about)).c_str());
    }
    ImGui::Checkbox("Project detail back", &set.dynaProject);
    ImGui::Checkbox("Keep sharp edges", &set.dynaSharp);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Edges stay exactly where they are. Off: they are rounded to the grid.");
    if (set.dynaSharp) {
      ImGui::SetNextItemWidth(width);
      ImGui::SliderFloat("##sharp", &set.dynaAngle, 10, 90, "Sharper than %.0f degrees");
    }
    ImGui::Checkbox("Close holes", &set.dynaCloseHoles);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Off: an open surface stays open and its rim stays in place");
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##extra", &set.dynaExtra, 0, 100, set.dynaExtra ? "Extra detail %d" : "Extra detail off");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Adds smaller faces only where the new surface would leave the old one");
    ImGui::Checkbox("Keep polygroups apart", &set.dynaApart);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Pieces of different polygroups stay separate. Off: pieces that touch are fused into one.");
    ImGui::Checkbox("Keep the detail as levels", &set.keepLevels);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("DynaMesh, ZRemesher and Decimate make the coarse level; finer ones over it take the detail there was");
    if (ImGui::Button("DynaMesh", {width, 0})) run("DynaMesh");
  };
  auto secZremesherBody = [&] {
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##faces", &set.remeshFaces, 500, 1000000, "Target faces %d", ImGuiSliderFlags_Logarithmic);
    {  // the target from what there is now
      const float gap = ImGui::GetStyle().ItemSpacing.x, third = (width - 2 * gap) / 3;
      const int now = int(std::min<std::size_t>(s.session->triangles() / 2, 4000000));
      auto part = [&](const char* name, double times) {
        if (ImGui::Button(name, {third, 0})) set.remeshFaces = std::clamp(int(now * times), 100, 1000000);
      };
      part("Half", 0.5), ImGui::SameLine(), part("Same", 1), ImGui::SameLine(), part("Double", 2);
    }
    ImGui::Checkbox("Quads", &set.remeshQuads);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Only four-sided faces that run along the form. Off: even triangles");
    if (set.remeshQuads) {
      ImGui::SetNextItemWidth(width);
      ImGui::SliderInt("##adapt", &set.remeshAdapt, 0, 100, set.remeshAdapt ? "Adaptive size %d" : "Adaptive size off");
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Smaller faces where the form bends more, larger ones where it is flat");
      ImGui::SetNextItemWidth(width);
      ImGui::SliderFloat("##dense", &set.remeshDense, 0.25f, 4, "Where masked: %.2f times the faces", ImGuiSliderFlags_Logarithmic);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Paint a mask where you want more faces (above 1) or fewer (below 1)");
      ImGui::Checkbox("Keep polygroup borders", &set.remeshGroups);
      ImGui::Checkbox("Both sides alike", &set.remeshMirror);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("With symmetry on, and a form that is the same on both sides, the faces are too");
      const float gap = ImGui::GetStyle().ItemSpacing.x, half = (width - gap) / 2;
      if (ImGui::Button(s.drawGuides ? "Stop drawing" : "Draw guide lines", {half, 0})) s.drawGuides = !s.drawGuides;
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Draw lines on the form that the rows of faces should run along");
      ImGui::SameLine();
      ImGui::BeginDisabled(s.guides.empty());
      if (ImGui::Button("Clear lines", {half, 0})) s.guides.clear();
      ImGui::EndDisabled();
    }
    if (ImGui::Button("ZRemesher", {width, 0})) s.drawGuides = false, run("ZRemesher");
  };
  auto secDecimationBody = [&] {
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##pct", &set.decimatePercent, 1, 90, "Keep %.0f %%");
    if (ImGui::Button("Decimate", {width, 0})) run("DecimationMaster");
  };
  auto secBrush = [&] {
  if (ImGui::CollapsingHeader("Brush##section", ImGuiTreeNodeFlags_DefaultOpen)) {
    {
      const float side = 72 * u;
      ImGui::Text("%s", sculpt::brushName(set.brush));
      ImGui::PushTextWrapPos(0);
      ImGui::TextDisabled("%s", sculpt::brushHelp(set.brush));
      ImGui::PopTextWrapPos();
      if (ImGui::Button("All brushes (B)", {width, 0})) s.palette = true, s.quickAt = {ImGui::GetItemRectMin().x - 640 * u, ImGui::GetItemRectMin().y - side};
    }
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##size", &set.size, 1, 500, "Draw Size %.0f", ImGuiSliderFlags_Logarithmic);
    ImGui::SetNextItemWidth(width);
    float z = set.intensity[b] * 100;
    if (ImGui::SliderFloat("##z", &z, 0, 100, "Z Intensity %.0f")) set.intensity[b] = z / 100;
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##focal", &set.focal[b], -100, 100, "Focal Shift %.0f");
    if (ImGui::RadioButton("ZAdd", !set.subtract)) set.subtract = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("ZSub", set.subtract)) set.subtract = true;
    ImGui::Checkbox("Front faces only", &set.frontOnly);
    bool pen = ImGui::Checkbox("Pen pressure sets strength", &set.pressureIntensity);
    pen = ImGui::Checkbox("Pen pressure sets size", &set.pressureSize) || pen;
    if (set.pressureIntensity || set.pressureSize) {
      ImGui::SetNextItemWidth(width);
      ImGui::SliderFloat("##soft", &set.penSoftness, 0, 100, "Pen softness %.0f");
      pen = ImGui::IsItemDeactivatedAfterEdit() || pen;
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Higher: a light touch already gives a strong stroke");
      const PenHeard heard = penHeard();
      char text[64];
      if (heard.driver) std::snprintf(text, sizeof text, "Pressure %.0f (%s)", heard.pressure * 100, heard.driver);
      else std::snprintf(text, sizeof text, "No pen seen yet");
      ImGui::ProgressBar(heard.driver ? heard.pressure : 0, {width, 0}, text);
#if defined(_WIN32)
      static const char* const drivers[] = {"Pen driver: automatic", "Pen driver: Windows Ink", "Pen driver: Wintab"};
      int d = int(set.penDriver);
      ImGui::SetNextItemWidth(width);
      if (ImGui::Combo("##driver", &d, drivers, int(PenDriver::Count))) set.penDriver = PenDriver(d), penDriver(set.penDriver), pen = true;
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("If the bar above stays empty while you press, try another one");
#endif
    }
    if (pen) writePen(set);
  }
  };
  auto secStrokeFeel = [&] {
  if (ImGui::CollapsingHeader("Stroke feel##section")) {
    sculpt::BrushFeel& feel = set.feel[b];
    ImGui::SetNextItemWidth(width * 0.62f);
    if (ImGui::BeginCombo("Falloff", sculpt::falloffName(feel.falloff))) {
      for (int f = 0; f < int(sculpt::Falloff::Count); ++f)
        if (ImGui::Selectable(sculpt::falloffName(sculpt::Falloff(f)), int(feel.falloff) == f)) feel.falloff = sculpt::Falloff(f);
      ImGui::EndCombo();
    }
    // The curve, from the middle of the brush (left) to its rim.
    float curve[32];
    for (int i = 0; i < 32; ++i) curve[i] = sculpt::falloffAt(feel.falloff, feel.own, float(i) / 31);
    ImGui::PlotLines("##curve", curve, 32, 0, nullptr, 0, 1.05f, {width, 44 * u});
    if (feel.falloff == sculpt::Falloff::Own)
      for (int i = 0; i < 5; ++i) {
        static const char* at[] = {"Middle", "1/4 out", "Half way", "3/4 out", "Rim"};
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(width * 0.62f);
        ImGui::SliderFloat(at[i], &feel.own[std::size_t(i)], 0, 1, "%.2f");
        ImGui::PopID();
      }
    ImGui::Checkbox("Accumulate", &feel.accumulate);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: however often a stroke crosses, it goes no farther than one stamp");
    ImGui::TextDisabled("Keep the stroke to");
    ImGui::Checkbox("The part it began on", &feel.byPart);
    ImGui::Checkbox("The polygroup it began on", &feel.byGroup);
    ImGui::Checkbox("What it reaches along the surface", &feel.byReach);
    ImGui::Checkbox("Away from open edges", &feel.byRim);
    ImGui::SetNextItemWidth(width * 0.62f);
    ImGui::SliderFloat("Plane offset", &feel.planeOffset, -0.5f, 0.5f, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lifts or lowers the plane of the clay, scrape and flatten brushes");
  }
  };
  auto secSavedBrushes = [&] {
  if (ImGui::CollapsingHeader("Saved brushes##section")) {
    readPresets(s);
    ImGui::SetNextItemWidth(width * 0.62f);
    ImGui::InputTextWithHint("##brushname", "Name", s.presetName, sizeof s.presetName);
    ImGui::SameLine();
    if (ImGui::Button("Save") && s.presetName[0] && !savePreset(s, s.presetName)) print("Could not write the brush file");
    for (std::size_t i = 0; i < s.presets.size(); ++i) {
      ImGui::PushID(int(i));
      if (ImGui::SmallButton("x")) {
        s.presets.erase(s.presets.begin() + std::ptrdiff_t(i));
        writePresets(s);
        ImGui::PopID();
        break;
      }
      ImGui::SameLine();
      if (ImGui::Selectable(s.presets[i].name.c_str())) usePreset(s, s.presets[i]);
      ImGui::PopID();
    }
  }
  };
  auto secAlpha = [&] {
  if (ImGui::CollapsingHeader("Alpha##section")) sculptAlphaGrid(width);
  };
  auto secStroke = [&] {
  if (ImGui::CollapsingHeader("Stroke##section")) sculptStrokeOptions();
  };
  auto secSymmetry = [&] {
  if (ImGui::CollapsingHeader("Symmetry##section", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Checkbox("X", &set.symX);
    ImGui::SameLine();
    ImGui::Checkbox("Y", &set.symY);
    ImGui::SameLine();
    ImGui::Checkbox("Z", &set.symZ);
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##radial", &set.radial, 1, 32, set.radial > 1 ? "Radial %d" : "Radial off");
    if (set.radial > 1) {
      ImGui::RadioButton("round X", &set.radialAxis, 0);
      ImGui::SameLine();
      ImGui::RadioButton("Y", &set.radialAxis, 1);
      ImGui::SameLine();
      ImGui::RadioButton("Z", &set.radialAxis, 2);
    }
    ImGui::Checkbox("About the world origin", &set.worldCentre);
  }
  };
  auto secSculptrisPro = [&] {
  if (ImGui::CollapsingHeader("Sculptris Pro##section", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Checkbox("Add detail under the brush", &set.dyntopo);
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##detail", &set.detail, 1, 10, "Detail %d");
    if (set.dyntopo && s.session->levels() > 1) ImGui::TextWrapped("Rests while the mesh has levels. Delete them to use it.");
  }
  };
  auto secDeformation = [&] {
  if (ImGui::CollapsingHeader("Deformation##section")) {
    ImGui::TextDisabled("All points that are not masked");
    static const char* shown[] = {"Smooth", "Relax", "Inflate", "Polish", "Polish by features", "Sharpen", "Noise", "Bend", "Twist", "Taper", "Stretch"};
    for (int f = 0; f < int(sculpt::Form::Count); ++f) {
      ImGui::PushID(f);
      ImGui::SetNextItemWidth(width * 0.58f);
      ImGui::SliderFloat(shown[f], &s.form[f], -100, 100, "%.0f");
      if (ImGui::IsItemDeactivatedAfterEdit()) {  // applied on letting go, and the slider goes back
        sculpt::FormChange c;
        c.form = sculpt::Form(f), c.amount = s.form[f] / 100, c.axis = s.formAxis, c.size = s.noiseSize;
        if (s.noiseAlpha) c.alpha = s.alphaAt(set.alpha[b]);
        s.session->deform(c);
        s.form[f] = 0;
      }
      ImGui::PopID();
    }
    ImGui::TextUnformatted("Bend, twist, taper, stretch along");
    for (int a = 0; a < 3; ++a) {
      if (a) ImGui::SameLine();
      ImGui::RadioButton(a == 0 ? "X##form" : a == 1 ? "Y##form" : "Z##form", &s.formAxis, a);
    }
    ImGui::SetNextItemWidth(width * 0.58f);
    ImGui::InputFloat("Noise size", &s.noiseSize, 0, 0, "%.3g");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("How far apart the bumps are, in model units; 0: a twentieth of the model");
    ImGui::Checkbox("Noise from the brush's alpha", &s.noiseAlpha);
  }
  };
  auto secGizmoAndProjection = [&] {
  if (ImGui::CollapsingHeader("Gizmo and projection##section")) {
    if (ImGui::Checkbox("Move gizmo", &s.gizmo)) s.gizmoSeen = std::size_t(-1);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Arrows move, rings turn, boxes size. Masked points stay.");
    if (ImGui::Button("Project from other meshes", {width, 0})) sculptProject(0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Takes the shape of the other meshes shown, where they lie near");
  }
  };
  auto secMorphTarget = [&] {
  if (ImGui::CollapsingHeader("Morph target##section")) {
    if (ImGui::Button("Store", {width / 3 - 4 * u, 0})) s.session->storeMorph();
    ImGui::SameLine();
    ImGui::BeginDisabled(!s.session->hasMorph());
    if (ImGui::Button("Switch", {width / 3 - 4 * u, 0})) s.session->switchMorph();
    ImGui::SameLine();
    if (ImGui::Button("Delete", {width / 3 - 4 * u, 0})) s.session->deleteMorph();
    ImGui::EndDisabled();
    ImGui::TextDisabled(s.session->hasMorph() ? "The Morph brush brings it back" : "No target stored");
  }
  };
  auto secLayers = [&] {
  if (ImGui::CollapsingHeader("Layers##section")) {
    ImGui::SetNextItemWidth(width * 0.62f);
    ImGui::InputTextWithHint("##layername", "Name", s.layerName, sizeof s.layerName);
    ImGui::SameLine();
    const auto layers = s.session->layers();
    if (ImGui::Button("New")) s.session->addLayer(s.layerName[0] ? std::string(s.layerName) : "Layer " + std::to_string(layers.size() + 1)), s.layerName[0] = 0;
    for (std::size_t i = 0; i < layers.size(); ++i) {
      ImGui::PushID(int(i));
      ImGui::TextUnformatted(layers[i].name.c_str());
      ImGui::SameLine();
      if (ImGui::SmallButton(layers[i].recording ? "Stop" : "Record")) layers[i].recording ? s.session->stopRecording() : void(s.session->recordLayer(int(i)));
      ImGui::SameLine();
      if (ImGui::SmallButton("Bake")) s.session->bakeLayer(int(i));
      ImGui::SameLine();
      if (ImGui::SmallButton("Delete")) s.session->deleteLayer(int(i));
      float value = s.layerDragged == int(i) ? s.layerValue : layers[i].strength;
      ImGui::BeginDisabled(layers[i].recording);
      ImGui::SetNextItemWidth(width);
      if (ImGui::SliderFloat("##strength", &value, -1, 2, "Strength %.2f")) s.layerDragged = int(i), s.layerValue = value;
      if (ImGui::IsItemDeactivatedAfterEdit()) s.session->setLayerStrength(int(i), value), s.layerDragged = -1;
      ImGui::EndDisabled();
      ImGui::PopID();
    }
    if (layers.empty()) ImGui::TextDisabled("Sculpt into a layer to turn it down or off later");
  }
  };
  auto secThicknessAndOffset = [&] {
  if (ImGui::CollapsingHeader("Thickness and offset##section")) {
    if (s.offset == 0) s.offset = diagonal * 0.01f;
    if (s.wall == 0) s.wall = diagonal * 0.02f;
    if (s.extract == 0) s.extract = diagonal * 0.01f;
    ImGui::SetNextItemWidth(width);
    ImGui::DragFloat("##wall", &s.wall, diagonal * 0.001f, diagonal * 0.001f, diagonal, "Wall %.3f");
    ImGui::RadioButton("Inside", &s.wallSide, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Outside", &s.wallSide, 1);
    ImGui::SameLine();
    ImGui::RadioButton("Both", &s.wallSide, 2);
    ImGui::Checkbox("Close the rim", &s.wallRim);
    if (ImGui::Button("Give thickness / hollow", {width, 0})) run("SculptThickness");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("An open surface gets a wall; a closed shape is hollowed");
    ImGui::Separator();
    ImGui::SetNextItemWidth(width);
    ImGui::DragFloat("##offset", &s.offset, diagonal * 0.001f, -diagonal, diagonal, "Distance %.3f");
    if (ImGui::Button("Offset the surface", {width, 0})) run("SculptOffset");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Move the whole surface out, or in with a distance below zero");
    ImGui::Checkbox("With a wall round the mask", &s.offsetWall);
    if (ImGui::Button("Offset what is not masked", {width, 0})) run("OffsetPart");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Without the wall, a soft mask edge gives a slope");
    ImGui::Separator();
    ImGui::SetNextItemWidth(width);
    ImGui::DragFloat("##extract", &s.extract, diagonal * 0.001f, 0, diagonal, "Extract thickness %.3f");
    if (ImGui::Button("Extract the masked faces", {width, 0})) run("Extract");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("A copy of them, with a wall, as a part and polygroup of its own");
    ImGui::SetNextItemWidth(width);
    ImGui::SliderInt("##solidres", &s.solidResolution, 64, 512, "Accuracy %d");
  }
  };
  auto secHolesAndCaps = [&] {
  if (ImGui::CollapsingHeader("Holes and caps##section")) {
    const std::uint64_t version = s.layer->version();
    if (s.holesOf != version && !s.stroke.on) {
      s.holesOf = version, s.holePicked = -1;
      s.holes = sculpt::holes(s.session->mesh());
    }
    ImGui::Checkbox("Show holes", &s.showHoles);
    if (s.holes.empty()) {
      ImGui::TextDisabled("No holes");
    } else {
      ImGui::Text("%zu %s", s.holes.size(), s.holes.size() == 1 ? "hole" : "holes");
      for (std::size_t i = 0; i < s.holes.size() && i < 12; ++i) {
        ImGui::PushID(int(i));
        char label[64];
        std::snprintf(label, sizeof label, "Hole %zu: %zu points, %.3g round", i + 1, s.holes[i].rim.size(), double(s.holes[i].length));
        if (ImGui::Selectable(label, s.holePicked == int(i))) s.holePicked = int(i);
        ImGui::PopID();
      }
      if (ImGui::Button(s.pickHole ? "Click a hole's rim..." : "Pick in the view", {width, 0})) s.pickHole = !s.pickHole;
      ImGui::RadioButton("Smooth", &s.holeFill, 0);
      ImGui::SameLine();
      ImGui::RadioButton("Flat", &s.holeFill, 1);
      ImGui::SameLine();
      ImGui::RadioButton("Bulged", &s.holeFill, 2);
      if (s.holeFill == 2) {
        ImGui::SetNextItemWidth(width);
        ImGui::SliderFloat("##bulge", &s.bulge, -1, 1, "Bulge %.2f");
      }
      ImGui::BeginDisabled(s.holePicked < 0);
      if (ImGui::Button("Fill the picked hole", {width, 0})) run("FillHole");
      ImGui::EndDisabled();
      if (ImGui::Button("Close all", {half, 0})) run("FillMeshHoles");
      ImGui::SameLine();
      if (ImGui::Button("Cap all flat", {half, 0})) run("SculptCapFlat");
    }
    if (s.holePicked >= 0 && s.holePicked < int(s.holes.size())) {
      const sculpt::TriMesh m = s.pickedFor != s.holePicked || s.pickedOf != s.holesOf ? s.session->mesh() : sculpt::TriMesh{};
      if (!m.v.empty()) {
        s.pickedFor = s.holePicked, s.pickedOf = s.holesOf, s.pickedRim.clear();
        for (int p : s.holes[std::size_t(s.holePicked)].rim) s.pickedRim.push_back(m.v[std::size_t(p)]);
      }
    }
    ImGui::Separator();
    ImGui::RadioButton("Across X", &s.cutAxis, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Y", &s.cutAxis, 1);
    ImGui::SameLine();
    ImGui::RadioButton("Z", &s.cutAxis, 2);
    float at = s.cutAt * 100;
    ImGui::SetNextItemWidth(width);
    if (ImGui::SliderFloat("##cutat", &at, 0, 100, "Position %.1f %%")) s.cutAt = at / 100;
    if (ImGui::IsItemActive() || ImGui::IsItemHovered()) s.planeShown = 2;
    static const char* sides[3][2] = {{"Keep right", "Keep left"}, {"Keep back", "Keep front"}, {"Keep above", "Keep below"}};
    if (ImGui::RadioButton(sides[s.cutAxis][0], s.cutKeepAbove)) s.cutKeepAbove = true;
    ImGui::SameLine();
    if (ImGui::RadioButton(sides[s.cutAxis][1], !s.cutKeepAbove)) s.cutKeepAbove = false;
    ImGui::Checkbox("Cap the cut", &s.cutCap);
    if (ImGui::Button("Cut", {width, 0})) run("SculptCut");
  }
  };
  auto secModifyTopology = [&] {
  if (ImGui::CollapsingHeader("Modify topology##section")) {
    ImGui::RadioButton("Mirror X", &s.mirrorAxis, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Y##m", &s.mirrorAxis, 1);
    ImGui::SameLine();
    ImGui::RadioButton("Z##m", &s.mirrorAxis, 2);
    ImGui::Checkbox("Keep the positive side", &s.cutKeepAbove);
    if (ImGui::Button("Mirror and weld", {width, 0})) run("MirrorAndWeld");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Adds the mirror image and joins the two where they meet");
    if (ImGui::Button("Symmetrize", {half, 0})) run("Symmetrize");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("The kept side is mirrored over the other one");
    ImGui::SameLine();
    if (ImGui::Button("Delete side", {half, 0})) run("DeleteSide");
    ImGui::Separator();
    ImGui::SetNextItemWidth(width);
    ImGui::InputFloat("##weld", &set.weldDistance, 0, 0, "Weld distance %.4f");
    // Counted again when the distance or the mesh has changed, and never during a stroke.
    if (const std::uint64_t version = s.layer->version(); !s.stroke.on && !ImGui::IsItemActive() && (s.weldOf != version || s.weldAsked != set.weldDistance) && s.session->triangles() <= 2000000)
      s.weldOf = version, s.weldAsked = set.weldDistance, s.weldWould = sculpt::weldCount(s.session->mesh(), set.weldDistance);
    if (s.session->triangles() <= 2000000) ImGui::TextDisabled("Weld would join %zu points", s.weldWould);
    if (ImGui::Button("Weld points", {width, 0})) run("Weld");
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##unweld", &s.unweldAngle, 1, 90, "Unweld sharper than %.0f degrees");
    if (ImGui::Button("Unweld", {width, 0})) run("Unweld");
    if (ImGui::Button("Unweld groups", {half, 0})) run("Unweld Groups");
    ImGui::SameLine();
    if (ImGui::Button("Unweld creases", {half, 0})) run("Unweld Creases");
    if (ImGui::Button("Split to parts", {width, 0})) run("SplitToParts");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Ends the sculpt: each loose part becomes an object of its own");
  }
  };
  auto secRepair = [&] {
  if (ImGui::CollapsingHeader("Repair##section")) {
    if (ImGui::Button("Fix normals", {half, 0})) run("UnifyMeshNormals");
    ImGui::SameLine();
    if (ImGui::Button("Check", {half, 0})) run("Check");
    if (ImGui::Button("Repair all", {width, 0})) run("MeshRepair");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Doubled faces, pinched points, normals, parts under 20 triangles, holes");
  }
  };
  auto secPolygroups = [&] {
  if (ImGui::CollapsingHeader("Polygroups##section")) {
    sculptGroupList(width);
    ImGui::Separator();
    pair("Group visible", "GroupVisible", "All that is shown becomes one polygroup", "Group masked", "GroupMasked", "The masked faces become a polygroup");
    pair("Auto groups", "AutoGroups", "One polygroup for each loose part", "By creases", "GroupsByCreases", "The areas that creases bound");
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##groupangle", &set.groupAngle, 1, 90, "Within %.0f degrees");
    if (ImGui::Button("Group by normals", {width, 0})) run("GroupsByNormals");
  }
  };
  auto secCreases = [&] {
  if (ImGui::CollapsingHeader("Creases##section")) {
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##creaseangle", &set.creaseAngle, 1, 90, "Sharper than %.0f degrees");
    pair("Crease edges", "CreaseByAngle", "Keep these edges sharp", "Crease PG", "CreasePG", "Keep the borders of polygroups sharp");
    if (ImGui::Button("UnCrease all", {width, 0})) run("UnCreaseAll");
  }
  };
  auto secVisibility = [&] {
  if (ImGui::CollapsingHeader("Visibility##section")) {
    ImGui::TextDisabled("Ctrl+Shift+drag: show only that\nwith Alt: hide it");
    ImGui::Checkbox("Lasso", &set.lasso);
    ImGui::SameLine();
    ImGui::Checkbox("Front only", &set.selectFront);
    pair("Show all", "VisShowAll", "Ctrl+Shift+click beside the mesh", "Invert", "VisInvert", "Ctrl+Shift+drag beside the mesh");
    pair("Grow", "VisGrow", "One ring of faces more", "Shrink", "VisShrink", "One ring of faces less");
    if (ImGui::Button("Delete hidden", {width, 0})) run("DeleteHidden");
    if (const std::size_t n = s.session->hiddenTriangles()) ImGui::TextDisabled("%s triangles hidden", thousands(n).c_str());
  }
  };
  auto secMasking = [&] {
  if (ImGui::CollapsingHeader("Masking##section")) {
    ImGui::TextDisabled("Ctrl paints it, Ctrl+Alt takes it off.\nCtrl+drag from beside the mesh: a box");
    pair("Clear", "MaskClear", "Ctrl+click beside the mesh", "Mask all", "MaskAll", "Hold everything");
    pair("Invert", "MaskInvert", "Hold what is free", "Blur", "MaskBlur", "A soft edge");
    pair("Sharpen", "MaskSharpen", "A hard edge", "Grow", "MaskGrow", "One ring more");
    pair("Shrink", "MaskShrink", "One ring less", "By cavity", "MaskByCavity", "Hold the hollows");
    pair("By smoothness", "MaskBySmoothness", "Hold the flat places", "Borders", "MaskBorders", "Hold the open edges");
    pair("Group borders", "MaskGroupBorders", "Hold where polygroups meet", "Creases", "MaskCreases", "Hold the creased edges");
  }
  };
  auto secMaterialAndLook = [&] {
  if (ImGui::CollapsingHeader("Material and look##section", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Text("%s", render::clayName(set.clay));
    sculptMaterialGrid(width);
    ImGui::Checkbox("Polyframe, show the faces (Shift+F)", &set.polyframe);
    ImGui::Checkbox("Faceted", &set.faceted);
  }
  };
  auto secGeometry = [&] {
    if (ImGui::CollapsingHeader("Geometry##section", ImGuiTreeNodeFlags_DefaultOpen)) {
      secSubdivisionBody();
      ImGui::Separator();
      secDynameshBody();
      ImGui::Separator();
      secZremesherBody();
      ImGui::Separator();
      secDecimationBody();
    }
  };
  auto secSubdivision = [&] {
    if (ImGui::CollapsingHeader("Subdivision##section", ImGuiTreeNodeFlags_DefaultOpen)) secSubdivisionBody();
  };
  auto secDynamesh = [&] {
    if (ImGui::CollapsingHeader("DynaMesh##section")) secDynameshBody();
  };
  auto secZremesher = [&] {
    if (ImGui::CollapsingHeader("ZRemesher##section")) secZremesherBody();
  };
  auto secDecimation = [&] {
    if (ImGui::CollapsingHeader("Decimation##section")) secDecimationBody();
  };
  // The new screen keeps ZBrush's order.
  const std::function<void()> today[] = {[&] { secBrush(); }, [&] { secStrokeFeel(); }, [&] { secSavedBrushes(); }, [&] { secAlpha(); }, [&] { secStroke(); }, [&] { secSymmetry(); }, [&] { secSculptrisPro(); }, [&] { secGeometry(); }, [&] { secDeformation(); }, [&] { secGizmoAndProjection(); }, [&] { secMorphTarget(); }, [&] { secLayers(); }, [&] { secThicknessAndOffset(); }, [&] { secHolesAndCaps(); }, [&] { secModifyTopology(); }, [&] { secRepair(); }, [&] { secPolygroups(); }, [&] { secCreases(); }, [&] { secVisibility(); }, [&] { secMasking(); }, [&] { secMaterialAndLook(); }};
  const std::function<void()> ordered[] = {[&] { secBrush(); }, [&] { secStrokeFeel(); }, [&] { secSavedBrushes(); }, [&] { secAlpha(); }, [&] { secStroke(); }, [&] { secSymmetry(); }, [&] { secSubdivision(); }, [&] { secLayers(); }, [&] { secMorphTarget(); }, [&] { secDynamesh(); }, [&] { secSculptrisPro(); }, [&] { secZremesher(); }, [&] { secDecimation(); }, [&] { secModifyTopology(); }, [&] { secThicknessAndOffset(); }, [&] { secHolesAndCaps(); }, [&] { secPolygroups(); }, [&] { secCreases(); }, [&] { secVisibility(); }, [&] { secMasking(); }, [&] { secDeformation(); }, [&] { secGizmoAndProjection(); }, [&] { secRepair(); }, [&] { secMaterialAndLook(); }};
  const std::span<const std::function<void()>> show = set.newScreen ? std::span<const std::function<void()>>(ordered) : std::span<const std::function<void()>>(today);
  for (const auto& section : show) {
    section();
    if (!s.active()) return;  // the section ended the sculpt (Split to parts)
  }
  ImGui::Dummy({1, 8 * u});
}

}  // namespace ak::app
