// The Reverse engineering window.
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

namespace ak::app {
namespace {

std::string number(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.4g", v);
  return b;
}

// A whole number that is worked out unless "Auto" is unticked.
void autoInt(const char* label, const char* tip, bool& automatic, int& value, int estimate, int least) {
  ImGui::PushID(label);
  if (automatic) value = estimate;
  ImGui::BeginDisabled(automatic);
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
  ImGui::InputInt("##v", &value, 0, 0);
  value = std::max(value, least);
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::Checkbox("Auto", &automatic);
  ImGui::SameLine();
  ImGui::TextUnformatted(label);
  if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
  ImGui::PopID();
}

// A stage's heading, with what has come of it so far at the right.
bool stage(const char* label, const std::string& state, bool openAtFirst = false) {
  const bool open = ImGui::CollapsingHeader(label, openAtFirst ? ImGuiTreeNodeFlags_DefaultOpen : 0);
  if (!state.empty()) {
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const float wide = ImGui::CalcTextSize(state.c_str()).x, pad = ImGui::GetStyle().FramePadding.x;
    if (b.x - a.x > wide + ImGui::CalcTextSize(label).x + 6 * pad + ImGui::GetFontSize())
      ImGui::GetWindowDrawList()->AddText({b.x - wide - 2 * pad, a.y + ImGui::GetStyle().FramePadding.y}, ImGui::GetColorU32(ImGuiCol_Text, 0.65f), state.c_str());
  }
  return open;
}

std::string counted(std::size_t n, const char* one, const char* more) {
  std::string s = std::to_string(n);
  for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(std::size_t(i), ",");
  return s + " " + (n == 1 ? one : more);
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

ReversePanel::ReversePanel(Document& doc, Print print, Run run) : doc_(doc), print_(std::move(print)), run_(std::move(run)) {
  CommandDef d;
  d.name = "ReverseEngineer";
  d.help = "Show or hide the Reverse engineering window: mesh to surfaces, stage by stage";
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
  say_.clear(), checked_.clear(), headline_.clear(), detail_.clear();
}

bool ReversePanel::command(const std::string& line) {
  auto a = splitArgs(line);
  if (a.empty()) return false;
  std::string c = a[0];
  for (auto& ch : c) ch = char(std::tolower((unsigned char)ch));
  if (c != "reverseengineer") return false;
  open_ = !open_;
  if (open_) useSelection();
  return true;
}

MeshPtr ReversePanel::mesh() const {
  auto o = doc_.get(mesh_);
  return o ? mesh::of(o->shape) : nullptr;
}
MeshPtr ReversePanel::network() const {
  auto o = doc_.get(net_);
  return o ? mesh::of(o->shape) : nullptr;
}

void ReversePanel::useSelection() {
  for (ObjectId id : doc_.selection()) {
    auto o = doc_.get(id);
    if (!o || !mesh::of(o->shape)) continue;
    if (o->name == "Patch network") {
      net_ = id;
      continue;
    }
    if (id != mesh_) mesh_ = id, net_ = gridId_ = surfaces_ = 0, estimated_ = false, say_.clear(), checked_.clear(), headline_.clear(), detail_.clear();
    break;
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
  start("Estimating", [this, m, tol, fold](const reverse::Progress&) -> Apply {
    const auto e = reverse::estimate(*m, tol, fold);
    return [this, e] {
      estimate_ = e, estimated_ = true;
      if (autoTolerance_) tolerance_ = e.tolerance;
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
  surfaces_ = doc_.add(std::move(o));
  hide(from);
  if (net_) hide(net_);
  if (gridId_) hide(gridId_);
  doc_.clearSelection();  // no gumball left standing on what is now hidden
  say_.clear();
  detail_ = r.summary(tolerance);
  char share[16];
  std::snprintf(share, sizeof share, "%.4g", std::floor(r.deviation.within * 1e4) / 100);
  headline_ = counted(std::size_t(r.faces), "surface", "surfaces") + (r.solid ? ", one closed solid" : ", open") + "\n" + share + "% of the mesh within " + number(tolerance) + " mm, farthest " + number(std::max(r.deviation.max, r.overshoot)) + " mm";
  for (auto& n : r.notes) headline_ += "\nNote: " + n;
  print_(detail_);
}

void ReversePanel::frame(float scale) {
  take();
  if (open_) window(scale);
}

void ReversePanel::running(float s) {
  std::string now;
  {
    std::lock_guard<std::mutex> g(job_->lock);
    now = job_->progress;
  }
  // once there is a first result, a long job may be told that it will do
  const std::string bettering = reverse::kBettering;
  const bool some = enough_ && now.compare(0, bettering.size(), bettering) == 0;
  if (some) now = "First result ready, making it better: " + now.substr(bettering.size());
  const int seconds = int(std::chrono::duration<double>(std::chrono::steady_clock::now() - job_->since).count());
  char label[96];
  std::snprintf(label, sizeof label, "%s  %d:%02d", stage_.c_str(), seconds / 60, seconds % 60);
  ImGui::ProgressBar(-0.6f * float(ImGui::GetTime()), {-1, 24 * s}, label);
  ImGui::TextWrapped("%s", now.empty() ? "Working..." : now.c_str());
  if (some) {
    ImGui::BeginDisabled(*enough_ || job_->cancel);
    if (ImGui::Button(*enough_ ? "Finishing..." : "Use the best so far")) *enough_ = true;
    ImGui::EndDisabled();
    ImGui::SameLine();
  }
  ImGui::BeginDisabled(job_->cancel);
  if (ImGui::Button(job_->cancel ? "Stopping..." : "Cancel")) job_->cancel = true;
  ImGui::EndDisabled();
}

void ReversePanel::outcome() {
  if (!headline_.empty() && doc_.get(surfaces_)) {
    ImGui::TextWrapped("%s", headline_.c_str());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", detail_.c_str());
    const MeshPtr m = mesh();
    if (ImGui::Button("Deviation colours") && m) colours(m);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Shows on the mesh how far the surfaces lie from it, everywhere.");
    ImGui::SameLine();
    if (ImGui::Button("Export STEP...")) {
      show(surfaces_);
      doc_.selectOnly({surfaces_});
      run_("Export");
    }
  }
  if (!say_.empty()) ImGui::TextWrapped("%s", say_.c_str());
}

void ReversePanel::colours(const MeshPtr& m) {
  const TopoDS_Shape made = doc_.get(surfaces_)->shape;
  const ObjectId of = surfaces_;
  const double tol = tolerance_ > 0 ? tolerance_ : estimate_.tolerance;
  start("Deviation", [this, m, made, of, tol](const reverse::Progress& p) -> Apply {
    p("measuring");
    std::vector<double> at;
    const auto d = reverse::deviation(*m, made, tol, &at);
    return [this, bands = reverse::deviationBands(*m, at, tol), of, text = d.describe(tol)] {
      Transaction tx(doc_, "Deviation colours");
      for (auto& band : bands) {
        const ObjectId shown = addMesh(band.mesh, band.name, "Deviation", {160, 160, 160});
        Object copy = *doc_.get(shown);
        copy.color = band.color;
        copy.userText["Deviation"] = band.name;  // shown without the mesh's wires over it
        doc_.replace(shown, copy);
      }
      hide(of);
      say_ = text + ". Blue to green is well within, yellow is near the limit, orange and red are over.";
      print_(say_);
    };
  });
}

void ReversePanel::window(float s) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowSize({390 * s, 600 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos({vp->WorkPos.x + 165 * s, vp->WorkPos.y + 70 * s}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSizeConstraints({320 * s, 220 * s}, {vp->WorkSize.x, vp->WorkSize.y});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  bool on = open_;
  if (ImGui::Begin("Reverse engineering", &on, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    const bool busy = job_ != nullptr;
    const MeshPtr m = mesh();

    // ---- what it works on
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Use selected mesh")) useSelection();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (!m) ImGui::TextDisabled("Select a mesh first");
    else if (estimated_) ImGui::Text("%zu triangles, %s mm across", estimate_.triangles, number(estimate_.size).c_str());
    else ImGui::TextDisabled("Reading the mesh...");

    ImGui::BeginDisabled(busy || !m || !estimated_);
    ImGui::SeparatorText("Tolerance");
    ImGui::BeginDisabled(autoTolerance_);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
    ImGui::InputDouble("##tol", &tolerance_, 0, 0, "%.4g mm");
    const bool edited = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool toggled = ImGui::Checkbox("Auto##tol", &autoTolerance_);
    ImGui::SameLine();
    ImGui::TextUnformatted("Stay within");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("How far the surface may lie from the mesh. The other values follow from it.");
    if ((edited && tolerance_ > 0) || toggled) refresh();

    const double tol = tolerance_ > 0 ? tolerance_ : estimate_.tolerance;
    const double fold = foldAngle_;

    if (job_) {
      ImGui::EndDisabled();
      running(s);
      ImGui::BeginDisabled();
    } else {
      if (ImGui::Button("Auto surface: all stages", {-1, 30 * s})) {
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
        net_ = 0;
        start("Auto surface", [this, m, o, from, tag](const reverse::Progress& p) -> Apply {
          const auto r = reverse::autoSurface(*sound(m, p), o, p);
          const auto names = nameFresh(r.shape, tag);
          return [this, r, from, tag, names, t = o.fit.tolerance] { addSurfaces(from, r, tag, names, t); };
        });
      }
      if (m && estimated_) {
        const double needs = reverse::memoryFor(estimate_.triangles, autoPatches_ ? estimate_.patches : patches_, autoControl_ ? estimate_.control : control_);
        ImGui::TextDisabled("Starts with about %d patches, needs about %s MB", autoPatches_ ? estimate_.patches : patches_, number(std::ceil(needs / 1e6)).c_str());
        if (needs > room()) ImGui::TextColored({0.9f, 0.55f, 0.15f, 1}, "That is more than this computer has to spare (%s MB).\nUse fewer patches or control points, or a larger tolerance.", number(std::floor(room() / 1e6)).c_str());
      }
      outcome();
    }

    ImGui::SeparatorText("Stage by stage");
    // ---- the stages
    if (stage("1  Mesh doctor", checked_)) {
      const bool check = ImGui::Button("Check");
      ImGui::SameLine();
      const bool mend = ImGui::Button("Repair");
      if (check || mend) {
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
    }
    if (stage("2  Contour lines", "")) {
      float f = float(foldAngle_), k = float(sensitivity_);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Sharp edge above", &f, 5, 90, "%.0f deg")) foldAngle_ = f;
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Crest lines", &k, 0, 1, "%.2f")) sensitivity_ = k;
      if (ImGui::Button("Detect contours"))
        show(mesh_), run_("DetectContours #" + std::to_string(mesh_) + " FoldAngle=" + number(foldAngle_) + " Sensitivity=" + number(sensitivity_) + " Enter");
    }
    if (const MeshPtr n = network(); stage("3  Patches", n ? counted(n->f.size(), "patch", "patches") : "", true)) {
      autoInt("Patch count", "How many four-sided patches to lay. Auto takes it from the tolerance.", autoPatches_, patches_, estimate_.patches, 6);
      float follow = float(follow_);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Smaller where it bends", &follow, 0, 1, "%.2f")) follow_ = follow;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("0 = all patches of one size, the smoothest flow.\n1 = small patches in tight places, large ones where it is flat.");
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      ImGui::InputInt("Most patches (0 = no limit)", &mostPatches_, 0, 0);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Auto surface adds patches where the form asks for them, up to this many.");
      mostPatches_ = std::max(mostPatches_, 0);
      if (ImGui::Button("Construct patches")) {
        reverse::LayoutOptions o;
        o.patches = patches_;
        o.tolerance = tol;
        o.foldAngle = fold;
        o.follow = follow_;
        start("Construct patches", [this, m, o](const reverse::Progress& p) -> Apply {
          Mesh net = reverse::layout(*sound(m, p), o, p);
          return [this, net] {
            Transaction tx(doc_, "Construct patches");
            const std::size_t n = net.f.size();
            net_ = addMesh(net, "Patch network", "Patch network", {30, 150, 230});
            say_ = std::to_string(n) + " patches laid. Move the network's points if you like.";
            print_(say_);
          };
        });
      }
    }
    if (stage("4  Grids", doc_.get(gridId_) ? "laid" : "")) {
      autoInt("Grid per patch", "Grid points along each patch side.", autoGrid_, grid_, estimate_.resolution, 2);
      ImGui::BeginDisabled(!network());
      if (ImGui::Button("Construct grids")) {
        const MeshPtr n = network();
        const int res = grid_;
        start("Construct grids", [this, m, n, res](const reverse::Progress& p) -> Apply {
          auto g = reverse::grid(*m, *n, res, p);
          return [this, g] {
            Transaction tx(doc_, "Construct grids");
            gridId_ = addMesh(g.mesh, "Patch grid", "Patch grid", {120, 170, 215});
            say_ = "Grid of " + std::to_string(g.resolution) + " x " + std::to_string(g.resolution) + " on each patch" +
                   (g.tangled ? ", " + std::to_string(g.tangled) + " tangled cells in red" : ", none tangled");
            print_(say_);
          };
        });
      }
      ImGui::EndDisabled();
    }
    if (auto made = doc_.get(surfaces_); stage("5  Fit surfaces", made ? "done" : "", true)) {
      ImGui::RadioButton("Adaptive", &method_, 0);
      ImGui::SameLine();
      ImGui::RadioButton("Constant", &method_, 1);
      autoInt("Control points", "Control points along each patch side (adaptive starts here).", autoControl_, control_, estimate_.control, 4);
      ImGui::BeginDisabled(method_ != 0);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      ImGui::InputInt("Most control points (0 = no limit)", &mostControl_, 0, 0);
      mostControl_ = mostControl_ <= 0 ? 0 : std::max(mostControl_, 4);
      ImGui::EndDisabled();
      float stray = float(outliers_);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Stray points (%)", &stray, 0, 5, "%.1f")) outliers_ = stray;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("This share of the mesh's points may lie beyond the tolerance and is not chased.\n0 = chase every point. Also used by Auto surface.");
      float t = float(tension_);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Surface tension", &t, 0.05f, 4, "%.2f", ImGuiSliderFlags_Logarithmic)) tension_ = t;
      ImGui::Checkbox("Join patches into few surfaces", &join_);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Patches that run on into each other become one surface. The form stays exactly the same.");
      ImGui::RadioButton("Tangent (G1)", &continuity_, 0);
      ImGui::SameLine();
      ImGui::RadioButton("Position only (G0)", &continuity_, 1);
      ImGui::BeginDisabled(!network());
      if (ImGui::Button("Fit surfaces")) {
        reverse::FitOptions o;
        o.tolerance = tol;
        o.foldAngle = fold;
        o.fairness = tension_;
        o.adaptive = method_ == 0;
        o.control = control_;
        o.maxControl = mostControl_;
        o.outliers = outliers_;
        o.tangent = continuity_ == 0;
        o.join = join_ ? grow_ : 0;
        o.memory = room();
        const MeshPtr n = network();
        const ObjectId from = mesh_;
        const std::string tag = nextTag("reverse");
        start("Fit surfaces", [this, m, n, o, from, tag](const reverse::Progress& p) -> Apply {
          const auto r = reverse::fit(*sound(m, p), *n, o, p);
          const auto names = nameFresh(r.shape, tag);
          return [this, r, from, tag, names, t = o.tolerance] { addSurfaces(from, r, tag, names, t); };
        });
      }
      ImGui::EndDisabled();
    }
    ImGui::EndDisabled();
  }
  ImGui::End();
  ImGui::PopStyleVar();
  open_ = on;
}

}  // namespace ak::app
