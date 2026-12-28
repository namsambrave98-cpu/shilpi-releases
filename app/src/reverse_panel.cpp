// Wrap: what its stages do. How it looks is in wrap_side.cpp.
#include "reverse_panel.hpp"

#include "free_memory.hpp"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/naming.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace ak::app {
namespace {

std::string number(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.4g", v);
  return b;
}

std::string plain(std::size_t n) {  // 12,345
  std::string s = std::to_string(n);
  for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(std::size_t(i), ",");
  return s;
}

// The stages that lay patches need a sound mesh: a faulty one is mended first, on a copy, so that
// the model's own mesh stays as it is. The same mesh is always mended the same way.
MeshPtr sound(const MeshPtr& m, const reverse::Progress& p) {
  p("checking the mesh");
  if (reverse::examine(*m).problems() == 0) return m;
  p("mending a copy of the mesh");
  return std::make_shared<const Mesh>(reverse::repair(*m, reverse::beforeSurfaces(*m), nullptr));
}

}  // namespace

ReversePanel::ReversePanel(Document& doc, Print print, Run run, Dock dock) : doc_(doc), print_(std::move(print)), run_(std::move(run)), dock_(std::move(dock)) {
  CommandDef d;
  d.name = "ReverseEngineer";
  d.help = "Wrap a mesh in smooth surfaces, by itself or stage by stage: brings up the Wrap tab";
  d.group = "Mesh";
  d.persona = Persona::All;
  d.modifiesDocument = false;
  d.run = [](CommandContext&) { throw std::runtime_error("this works in the app"); };
  CommandRegistry::instance().add(std::move(d));
}

ReversePanel::~ReversePanel() { stop(); }

void ReversePanel::stop() {
  if (!job_) return;
  job_->cancel = true;
  if (job_->thread.joinable()) job_->thread.join();
  job_.reset();
}

void ReversePanel::documentReplaced() {
  stop();
  mesh_ = net_ = gridId_ = surfaces_ = 0;
  estimated_ = false;
  forget();
}

void ReversePanel::forget() {
  for (auto* t : {&say_, &checked_, &contours_, &grids_, &surfaced_, &headline_, &detail_}) t->clear();
}

bool ReversePanel::command(const std::string& line, bool typed) {
  auto a = splitArgs(line);
  if (a.empty()) return false;
  std::string c = a[0];
  for (auto& ch : c) ch = char(std::tolower((unsigned char)ch));
  if (c == "reverseengineer") {
    if (dock_ && dock_()) open_ = false;
    else open_ = !open_;
    useSelection();
    return true;
  }
  if (!typed || a.size() > 1 || (!open_ && ImGui::GetFrameCount() - docked_ > 2)) return false;
  static const std::pair<const char*, void (*)(ReversePanel&)> stages[] = {
      {"autosurface", [](ReversePanel& p) { p.runAuto(); }},           {"meshtosurfaces", [](ReversePanel& p) { p.runAuto(); }},
      {"meshdoctor", [](ReversePanel& p) { p.runDoctor(p.checked_ == "needs repair"); }},
      {"detectcontours", [](ReversePanel& p) { p.runContours(); }},    {"constructpatches", [](ReversePanel& p) { p.runPatches(); }},
      {"constructgrids", [](ReversePanel& p) { p.runGrids(); }},       {"fitsurfaces", [](ReversePanel& p) { p.runFit(); }},
      {"surfacedeviation", [](ReversePanel& p) { if (const auto m = p.mesh(); m && p.doc_.get(p.surfaces_)) p.colours(m); }}};
  for (auto& [name, go] : stages) {
    if (c != name) continue;
    useSelection();
    if (!mesh()) return false;                          // it asks for one itself
    if (c == "surfacedeviation" && !doc_.get(surfaces_)) return false;
    if (job_ && stage_ != "Reading the mesh") return print_("Wrap is busy: " + stage_), true;
    if (!estimated_) return next_ = line, true;         // as soon as the mesh is read
    go(*this);
    return true;
  }
  return false;
}

MeshPtr ReversePanel::mesh() const {
  auto o = doc_.get(mesh_);
  return o ? mesh::of(o->shape) : nullptr;
}
MeshPtr ReversePanel::network() const {
  auto o = doc_.get(net_);
  return o ? mesh::of(o->shape) : nullptr;
}

// A mesh of the user's, and not one that shows a stage's outcome.
bool ReversePanel::take(ObjectId id) {
  auto o = doc_.get(id);
  if (!o || !mesh::of(o->shape) || o->name == "Patch grid" || o->userText.count("Deviation")) return false;
  if (o->name == "Patch network") return net_ = id, false;
  if (id != mesh_) mesh_ = id, net_ = gridId_ = surfaces_ = 0, estimated_ = false, forget();
  return true;
}

void ReversePanel::useSelection() {
  for (ObjectId id : doc_.selection())
    if (take(id)) break;
  if (mesh() && !estimated_) refresh();
}

// What is selected is worked on; what was worked on stays when the selection goes.
void ReversePanel::followSelection() {
  if (job_) return;
  const auto& now = doc_.selection();
  if (now.size() == 1 && *now.begin() != followed_) followed_ = *now.begin(), take(followed_);
  else if (now.empty()) followed_ = 0;
  if (!mesh_ && now.empty()) {  // the only mesh there is needs no picking
    ObjectId only = 0;
    int count = 0;
    if (const auto v = doc_.changeCounter(); v != looked_) {
      looked_ = v;
      for (ObjectId id : doc_.objectIds())
        if (auto o = doc_.get(id); o && !o->hidden && mesh::of(o->shape)) only = id, ++count;
      if (count == 1) take(only);
    }
  }
  if (mesh() && !estimated_) refresh();
}

double ReversePanel::room() const { return free_ > 0 ? free_ * 0.6 : 4e9; }

void ReversePanel::refresh() {
  const MeshPtr m = mesh();
  if (!m || job_) return;
  free_ = freeMemory();
  const double tol = autoTolerance_ ? 0 : tolerance_;
  const double fold = foldAngle_;
  start("Reading the mesh", [this, m, tol, fold](const reverse::Progress&) -> Apply {
    const auto e = reverse::estimate(*m, tol, fold);
    return [this, e] {
      estimate_ = e, estimated_ = true;
      if (autoTolerance_) tolerance_ = e.tolerance;
      if (!next_.empty()) command(std::exchange(next_, {}), true);
    };
  });
}

void ReversePanel::start(const std::string& stage, Work work) {
  if (job_) return;
  free_ = freeMemory();
  stage_ = stage;
  job_ = std::make_unique<Job>();
  Job* j = job_.get();
  j->thread = std::thread([j, work = std::move(work)] {
    try {
      auto apply = work([j](const std::string& s) {
        if (j->cancel) throw GeometryError("cancelled");
        if (s.empty()) return;
        std::lock_guard<std::mutex> g(j->lock);
        j->progress = s;
      });
      std::lock_guard<std::mutex> g(j->lock);
      j->apply = std::move(apply);
    } catch (const std::exception& e) {
      std::lock_guard<std::mutex> g(j->lock);
      j->error = e.what();
    } catch (...) {
      std::lock_guard<std::mutex> g(j->lock);
      j->error = "the geometry kernel failed";
    }
    j->done = true;
  });
}

int ReversePanel::saidBy() const {
  return stage_ == "Mesh doctor" ? 0 : stage_ == "Making patches" ? 2 : stage_ == "Making grids" ? 3 : stage_ == "Fitting surfaces" ? 4 : -1;
}

void ReversePanel::take() {
  if (!job_ || !job_->done || doc_.inTransaction()) return;
  job_->thread.join();
  const auto job = std::move(job_);
  if (job->cancel) say_ = stage_ + " cancelled";
  else if (!job->error.empty()) {
    say_ = stage_ + ": " + job->error;
    print_(say_);
  } else if (job->apply) {
    try {
      job->apply();
    } catch (const std::exception& e) {
      say_ = stage_ + ": " + e.what();
      print_(say_);
    }
  }
  if (!say_.empty() && saidBy() >= 0) stageOpen_ = saidBy();
}

void ReversePanel::hide(ObjectId id) {
  auto o = doc_.get(id);
  if (!o || o->hidden) return;
  Object copy = *o;
  copy.hidden = 1;
  doc_.replace(id, copy);
}

void ReversePanel::show(ObjectId id) {
  auto o = doc_.get(id);
  if (!o || !o->hidden) return;
  Object copy = *o;
  copy.hidden = 0;
  doc_.replace(id, copy);
}

static std::string shareOf(double within) {
  char text[24];
  std::snprintf(text, sizeof text, "%.4g%%", std::floor(within * 1e4) / 100);
  return text;
}

void ReversePanel::hideColours() {
  std::vector<ObjectId> old;
  for (auto& [id, o] : doc_.state().objects)
    if (o->userText.count("Deviation") && !o->hidden) old.push_back(id);
  for (ObjectId id : old) hide(id);
}

ObjectId ReversePanel::addMesh(Mesh m, const std::string& name, const std::string& layer, Color color) {
  Object o;
  o.shape = mesh::toShape(std::move(m));
  o.names = nameFresh(o.shape, nextTag("reverse"));
  o.name = name;
  o.layer = doc_.addLayer(layer, color);
  return doc_.add(std::move(o));
}

void ReversePanel::addSurfaces(ObjectId from, const reverse::Result& r, const std::string& tag, const FaceNames& names, double tolerance) {
  Transaction tx(doc_, "Surfaces from mesh");
  Object o;
  o.shape = r.shape;
  o.names = names.empty() ? nameFresh(o.shape, tag) : names;
  if (auto src = doc_.get(from); src && !src->name.empty()) o.name = src->name + " surfaces";
  o.layer = doc_.state().currentLayer;
  if (surfaces_) hide(surfaces_);  // what an earlier run made makes room
  hideColours();
  surfaces_ = doc_.add(std::move(o));
  hide(from);
  if (net_) hide(net_);
  if (gridId_) hide(gridId_);
  doc_.clearSelection();  // no gumball left standing on what is now hidden
  say_.clear();
  detail_ = r.summary(tolerance);
  surfaced_ = plain(std::size_t(r.faces));
  ++results_;
  headline_ = plain(std::size_t(r.faces)) + (r.faces == 1 ? " surface" : " surfaces") + (r.solid ? ", one closed solid" : "");
  within_ = shareOf(r.deviation.within), farthest_ = number(std::max(r.deviation.max, r.overshoot)) + " mm", limit_ = number(tolerance) + " mm";
  noted_ = r.notes.empty() ? "" : r.notes.front();
  print_(detail_);
}

void ReversePanel::frame(float scale) {
  take();
  if (open_ && ImGui::GetFrameCount() - docked_ > 2) window(scale);
}

void ReversePanel::colours(const MeshPtr& m) {
  const TopoDS_Shape made = doc_.get(surfaces_)->shape;
  const ObjectId of = surfaces_;
  const double tol = tolerance_ > 0 ? tolerance_ : estimate_.tolerance;
  start("Deviation", [this, m, made, of, tol](const reverse::Progress& p) -> Apply {
    p("measuring");
    std::vector<double> at;
    double over = 0;
    const auto d = reverse::deviation(*m, made, tol, &at, &over);
    return [this, bands = reverse::deviationBands(*m, at, tol), of, tol, d, over] {
      Transaction tx(doc_, "Deviation colours");
      hideColours();
      for (auto& band : bands) {
        const ObjectId shown = addMesh(band.mesh, band.name, "Deviation", {160, 160, 160});
        Object copy = *doc_.get(shown);
        copy.color = band.color;
        copy.userText["Deviation"] = band.name;  // shown without the mesh's wires over it
        doc_.replace(shown, copy);
      }
      hide(of);
      farthest_ = number(std::max(d.max, over)) + " mm", within_ = shareOf(d.within);
      say_ = "Blue to green is well within, yellow is near the limit, orange and red are over.";
      print_("Deviation: " + d.describe(tol));
      print_(say_);
    };
  });
}

// ---- the stages, each beside the app --------------------------------------------------------------------

void ReversePanel::runAuto() {
  const MeshPtr m = mesh();
  if (!m || job_) return;
  const double tol = tolerance_ > 0 ? tolerance_ : estimate_.tolerance, fold = foldAngle_;
  reverse::AutoOptions o;
  o.fit.tolerance = tol;
  o.fit.foldAngle = o.layout.foldAngle = fold;
  o.fit.fairness = tension_;
  o.fit.adaptive = method_ == 0;
  o.fit.control = autoControl_ ? 0 : control_;
  o.fit.maxControl = mostControl_;
  o.fit.outliers = outliers_;
  o.fit.tangent = continuity_ == 0;
  o.fit.join = join_ ? grow_ : 0;
  o.fit.memory = room();
  o.layout.follow = follow_;
  o.layout.patches = autoPatches_ ? 0 : patches_;
  o.maxPatches = mostPatches_;
  enough_ = std::make_shared<std::atomic<bool>>(false);
  o.enough = [e = enough_] { return e->load(); };
  const ObjectId from = mesh_;
  const std::string tag = nextTag("reverse");
  start("Wrapping", [this, m, o, from, tag](const reverse::Progress& p) -> Apply {
    auto r = reverse::autoSurface(*sound(m, p), o, p);
    p("measuring");
    reverse::measure(*m, r, o.fit.tolerance);
    const auto names = nameFresh(r.shape, tag);
    return [this, r, from, tag, names, t = o.fit.tolerance] { addSurfaces(from, r, tag, names, t); };
  });
}

void ReversePanel::runDoctor(bool mend) {
  const MeshPtr m = mesh();
  if (!m || job_) return;
  const ObjectId id = mesh_;
  start("Mesh doctor", [this, m, id, mend](const reverse::Progress& p) -> Apply {
    p("examining the mesh");
    const auto before = reverse::examine(*m);
    std::string report = before.describe();
    if (!mend || before.problems() == 0) return [this, report, sick = before.problems()] { say_ = report, checked_ = sick ? "needs repair" : "sound", print_(report); };
    p("repairing");
    std::string done;
    Mesh fixed = reverse::repair(*m, reverse::beforeSurfaces(*m), &done);
    report = "Mended: " + done + "\nAfter: " + reverse::examine(fixed).describe();
    return [this, id, report, fixed] {
      auto o = doc_.get(id);
      if (!o) return;
      Transaction tx(doc_, "Mesh doctor");
      Object copy = *o;
      copy.shape = mesh::toShape(fixed);
      copy.names = nameFresh(copy.shape, nextTag("reverse"));
      doc_.replace(id, copy);
      estimated_ = false;
      say_ = report, checked_ = "repaired", print_(report);
    };
  });
}

void ReversePanel::runContours() {
  if (!mesh() || job_) return;
  show(mesh_);
  run_("DetectContours #" + std::to_string(mesh_) + " FoldAngle=" + number(foldAngle_) + " Sensitivity=" + number(sensitivity_) + " Enter");
  contours_ = "drawn", stageOpen_ = 1;
}

void ReversePanel::runPatches() {
  const MeshPtr m = mesh();
  if (!m || job_) return;
  const double tol = tolerance_ > 0 ? tolerance_ : estimate_.tolerance, fold = foldAngle_;
  reverse::LayoutOptions o;
  o.patches = autoPatches_ ? 0 : patches_;
  o.tolerance = tol;
  o.foldAngle = fold;
  o.follow = follow_;
  start("Making patches", [this, m, o](const reverse::Progress& p) -> Apply {
    Mesh net = reverse::layout(*sound(m, p), o, p);
    return [this, net] {
      Transaction tx(doc_, "Make patches");
      const std::size_t n = net.f.size();
      if (net_) hide(net_);
      if (gridId_) hide(gridId_), gridId_ = 0;
      net_ = addMesh(net, "Patch network", "Patch network", {30, 150, 230});
      hide(mesh_);  // the two lie in each other
      say_ = std::to_string(n) + " patches laid. Move the network's points if you like.";
      print_(say_);
    };
  });
}

void ReversePanel::runGrids() {
  const MeshPtr m = mesh();
  if (!m || job_) return;
  const MeshPtr n = network();
  if (!n) return void((stage_ = "Making grids", stageOpen_ = 3, say_ = "Make patches first."));
  const int res = autoGrid_ ? estimate_.resolution : grid_;
  start("Making grids", [this, m, n, res](const reverse::Progress& p) -> Apply {
    auto g = reverse::grid(*m, *n, res, p);
    return [this, g] {
      Transaction tx(doc_, "Make grids");
      const std::size_t cells = std::max<std::size_t>(g.mesh.f.size(), 1);
      if (gridId_) hide(gridId_);
      gridId_ = addMesh(g.mesh, "Patch grid", "Patch grid", {120, 170, 215});
      if (net_) hide(net_);
      grids_ = std::to_string(g.resolution) + " x " + std::to_string(g.resolution);
      say_ = "Grid of " + grids_ + " on each patch" + (g.tangled ? ". " + number(std::max(0.1, std::round(1000.0 * double(g.tangled) / double(cells)) / 10)) + "% of the cells are tangled, in red: the surfaces smooth that out" : ", none tangled");
      print_(say_);
    };
  });
}

void ReversePanel::runFit() {
  const MeshPtr m = mesh();
  if (!m || job_) return;
  const double tol = tolerance_ > 0 ? tolerance_ : estimate_.tolerance, fold = foldAngle_;
  if (!network()) return void((stage_ = "Fitting surfaces", stageOpen_ = 4, say_ = "Make patches first."));
  reverse::FitOptions o;
  o.tolerance = tol;
  o.foldAngle = fold;
  o.fairness = tension_;
  o.adaptive = method_ == 0;
  o.control = autoControl_ ? estimate_.control : control_;
  o.maxControl = mostControl_;
  o.outliers = outliers_;
  o.tangent = continuity_ == 0;
  o.join = join_ ? grow_ : 0;
  o.memory = room();
  const MeshPtr n = network();
  const ObjectId from = mesh_;
  const std::string tag = nextTag("reverse");
  start("Fitting surfaces", [this, m, n, o, from, tag](const reverse::Progress& p) -> Apply {
    auto r = reverse::fit(*sound(m, p), *n, o, p);
    p("measuring");
    reverse::measure(*m, r, o.tolerance);
    const auto names = nameFresh(r.shape, tag);
    return [this, r, from, tag, names, t = o.tolerance] { addSurfaces(from, r, tag, names, t); };
  });
}

void ReversePanel::window(float s) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowSize({300 * s, 600 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos({vp->WorkPos.x + 165 * s, vp->WorkPos.y + 70 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSizeConstraints({240 * s, 220 * s}, {vp->WorkSize.x, vp->WorkSize.y});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  if (ImGui::Begin("Wrap", &open_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) body(s);
  ImGui::End();
  ImGui::PopStyleVar();
}

}  // namespace ak::app
