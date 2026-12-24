// The Reverse engineering window.
#include "reverse_panel.hpp"

#include <akriti/commands.hpp>
#include <akriti/geometry.hpp>
#include <akriti/mesh.hpp>
#include <akriti/naming.hpp>

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace ak::app {
namespace {

std::string number(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.4g", v);
  return b;
}

// A whole number that is worked out unless "Auto" is unticked.
void autoInt(const char* label, const char* tip, bool& automatic, int& value, int estimate, int least, int most) {
  ImGui::PushID(label);
  if (automatic) value = estimate;
  ImGui::BeginDisabled(automatic);
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
  ImGui::InputInt("##v", &value, 0, 0);
  value = std::clamp(value, least, most);
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::Checkbox("Auto", &automatic);
  ImGui::SameLine();
  ImGui::TextUnformatted(label);
  if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
  ImGui::PopID();
}

// The stages that lay patches need a sound mesh: a faulty one is mended first, on a copy, so that
// the model's own mesh stays as it is. The same mesh is always mended the same way.
MeshPtr sound(const MeshPtr& m, const reverse::Progress& p) {
  p("checking the mesh");
  if (reverse::examine(*m).problems() == 0) return m;
  p("mending a copy of the mesh");
  return std::make_shared<const Mesh>(reverse::repair(*m, {}, nullptr));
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
  say_.clear();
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
    if (id != mesh_) mesh_ = id, net_ = 0, estimated_ = false;
    break;
  }
  if (mesh() && !estimated_) refresh();
}

void ReversePanel::refresh() {
  const MeshPtr m = mesh();
  if (!m || job_) return;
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
  stage_ = stage;
  job_ = std::make_unique<Job>();
  Job* j = job_.get();
  j->thread = std::thread([j, work = std::move(work)] {
    try {
      auto apply = work([j](const std::string& s) {
        if (j->cancel) throw GeometryError("cancelled");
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
  say_ = r.summary(tolerance);
  print_(say_);
}

void ReversePanel::frame(float scale) {
  take();
  if (open_) window(scale);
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
      o.fit.resolution = useGrid_ && !autoGrid_ ? grid_ : 0;
      o.layout.patches = autoPatches_ ? 0 : patches_;
      o.maxPatches = mostPatches_;
      const ObjectId from = mesh_;
      const std::string tag = nextTag("reverse");
      net_ = 0;
      start("Auto surface", [this, m, o, from, tag](const reverse::Progress& p) -> Apply {
        const auto r = reverse::autoSurface(*sound(m, p), o, p);
        const auto names = nameFresh(r.shape, tag);
        return [this, r, from, tag, names, t = o.fit.tolerance] { addSurfaces(from, r, tag, names, t); };
      });
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
    ImGui::InputInt("Most patches (0 = no limit)", &mostPatches_, 0, 0);
    mostPatches_ = std::max(mostPatches_, 0);

    // ---- the stages
    if (ImGui::CollapsingHeader("1  Mesh doctor", ImGuiTreeNodeFlags_DefaultOpen)) {
      const bool check = ImGui::Button("Check");
      ImGui::SameLine();
      const bool mend = ImGui::Button("Repair");
      if (check || mend) {
        const ObjectId id = mesh_;
        start("Mesh doctor", [this, m, id, mend](const reverse::Progress& p) -> Apply {
          p("examining the mesh");
          const auto before = reverse::examine(*m);
          std::string report = before.describe();
          if (!mend || before.problems() == 0) return [this, report] { say_ = report, print_(report); };
          p("repairing");
          std::string done;
          Mesh fixed = reverse::repair(*m, {}, &done);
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
            say_ = report, print_(report);
          };
        });
      }
    }
    if (ImGui::CollapsingHeader("2  Contour lines")) {
      float f = float(foldAngle_), k = float(sensitivity_);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Sharp edge above", &f, 5, 90, "%.0f deg")) foldAngle_ = f;
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Crest lines", &k, 0, 1, "%.2f")) sensitivity_ = k;
      if (ImGui::Button("Detect contours"))
        show(mesh_), run_("DetectContours #" + std::to_string(mesh_) + " FoldAngle=" + number(foldAngle_) + " Sensitivity=" + number(sensitivity_) + " Enter");
    }
    if (ImGui::CollapsingHeader("3  Patches", ImGuiTreeNodeFlags_DefaultOpen)) {
      autoInt("Patch count", "How many four-sided patches to lay. Auto takes it from the tolerance.", autoPatches_, patches_, estimate_.patches, 12, 4000000);
      if (ImGui::Button("Construct patches")) {
        reverse::LayoutOptions o;
        o.patches = patches_;
        o.tolerance = tol;
        o.foldAngle = fold;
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
    if (ImGui::CollapsingHeader("4  Grids")) {
      autoInt("Grid per patch", "Grid points along each patch side.", autoGrid_, grid_, estimate_.resolution, 4, 64);
      ImGui::Checkbox("Fit to the grid only (smoother, faster)", &useGrid_);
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
    if (ImGui::CollapsingHeader("5  Fit surfaces", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::RadioButton("Adaptive", &method_, 0);
      ImGui::SameLine();
      ImGui::RadioButton("Constant", &method_, 1);
      autoInt("Control points", "Control points along each patch side (adaptive starts here).", autoControl_, control_, estimate_.control, 4, 18);
      ImGui::BeginDisabled(method_ != 0);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      ImGui::SliderInt("Most control points", &mostControl_, 4, 18);
      ImGui::EndDisabled();
      float stray = float(outliers_);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Stray points (%)", &stray, 0, 5, "%.1f")) outliers_ = stray;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("This share of the mesh's points may lie beyond the tolerance and is not chased.\n0 = chase every point. Also used by Auto surface.");
      float t = float(tension_);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.38f);
      if (ImGui::SliderFloat("Surface tension", &t, 0.05f, 4, "%.2f", ImGuiSliderFlags_Logarithmic)) tension_ = t;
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
        o.resolution = useGrid_ ? grid_ : 0;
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
    if (ImGui::CollapsingHeader("6  Check and export")) {
      ImGui::BeginDisabled(!doc_.get(surfaces_));
      if (ImGui::Button("Deviation colours")) {
        const TopoDS_Shape made = doc_.get(surfaces_)->shape;
        const ObjectId of = surfaces_;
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
      ImGui::SameLine();
      if (ImGui::Button("Export STEP...")) {
        show(surfaces_);
        doc_.selectOnly({surfaces_});
        run_("Export");
      }
      ImGui::EndDisabled();
    }
    ImGui::EndDisabled();

    // ---- what is going on
    if (job_) {
      std::string now;
      {
        std::lock_guard<std::mutex> g(job_->lock);
        now = job_->progress;
      }
      ImGui::Separator();
      ImGui::TextWrapped("%s: %s", stage_.c_str(), now.empty() ? "working..." : now.c_str());
      if (ImGui::Button(job_->cancel ? "Stopping..." : "Cancel")) job_->cancel = true;
    } else if (!say_.empty()) {
      ImGui::Separator();
      ImGui::TextWrapped("%s", say_.c_str());
    }
  }
  ImGui::End();
  ImGui::PopStyleVar();
  open_ = on;
}

}  // namespace ak::app
