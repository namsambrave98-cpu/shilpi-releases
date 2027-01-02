// The BIM screen when Lapin is there to be it, and the BIM model going between it and the open file.
// The file holds the model (Document::bimModel). Lapin works on a copy of its own in the temporary
// folder; what it holds is taken back on leaving the screen, on saving and on closing.
#include "app.hpp"

#include "bim_addon.hpp"
#include "file_dialog.hpp"
#include "lapin_screen.hpp"

#include <akriti/ai/bim.hpp>
#include <akriti/ai/revit.hpp>
#include <akriti/bim_plans.hpp>
#include <akriti/link/bim_make.hpp>
#include <akriti/link/bim_families.hpp>
#include <akriti/link/bim_library.hpp>
#include <akriti/work.hpp>
#include <akriti/link/lapin.hpp>

#include <GLFW/glfw3.h>
#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

#include <imgui.h>

#include <cmath>
#include <filesystem>
#include <random>

namespace ak::app {

namespace {
namespace fs = std::filesystem;

fs::file_time_type changedAt(const std::string& file) {
  std::error_code ec;
  const auto t = fs::last_write_time(fs::u8path(file), ec);
  return ec ? fs::file_time_type{} : t;
}
}  // namespace

// From the start, not from the first look at BIM: a command here must never find another window's Lapin, or
// one installed on its own, and build into that model.
void App::hookLapin() {
  link::setLapinHooks([this] { return bimReady() ? lapin_->enginePort() : 0; }, [this] { bimPull(); });
}

void App::bimAgain() { bimProject_ = 0; }

LapinScreen& App::lapinPage() {
  if (!lapin_) {
    void* hwnd = nullptr;
#if defined(_WIN32)
    hwnd = glfwGetWin32Window(window_);
#endif
    lapin_ = std::make_unique<LapinScreen>(hwnd);
  }
  return *lapin_;
}

// Lapin is up and holds this file's BIM model.
bool App::bimReady() {
  if (!lapin_ || !lapin_->running()) {
    bim_.reset();  // a Lapin opened again has another engine
    return false;
  }
  try {
    if (!bim_) {
      const int port = lapin_->enginePort();
      auto engine = port ? link::LapinEngine::connect(port) : nullptr;
      if (!engine) return false;  // still starting
      std::random_device rd;
      const auto file = (fs::temp_directory_path() / ("design-studio-bim-" + std::to_string(rd())) / "model.lapin").u8string();
      bim_ = std::make_unique<link::BimSync>(std::move(engine), std::string(file.begin(), file.end()));
      bimProject_ = 0;
    }
    if (bimProject_ != project_ || bimLoaded_ != doc_.bimModel()) {
      try {
        bim_->load(doc_.bimModel().get());
      } catch (const std::exception& e) {
        if (bimRefused_ != project_) {  // said once, in front: what is drawn there has nowhere to go
          bimRefused_ = project_;
          revitReport_ = std::string("The BIM model in this file could not be opened: ") + e.what() +
                         "\n\nThe file keeps it as it was. What you draw in BIM now will not be saved with the file."
                         "\nA newer BIM add-on may open it.";
        }
        throw;
      }
      bimRefused_ = 0;
      bimProject_ = project_, bimLoaded_ = doc_.bimModel(), bimSaved_ = changedAt(bim_->workFile());
      link::runBimOpen(bim_->engine(), doc_);
      loadBimLibrary();
    }
    for (auto& m : link::refreshFamilies(bim_->engine(), doc_)) print(m);
    return true;
  } catch (const std::exception& e) {
    print(std::string("BIM: ") + e.what());
    bim_.reset();
    bimNext_ = ImGui::GetTime() + 5.0;
    return false;
  }
}

bool App::bimPull(bool leaving) {
  if (!bim_ || bimProject_ != project_ || bimLoaded_ != doc_.bimModel() || !lapin_ || !lapin_->running()) return false;
  try {
    // The layers of this file shown in Lapin as a background are not part of the model: out while it is taken,
    // or its surfaces would come back to 3D as second copies.
    const bool background = !leaving && persona_ == Persona::Bim && !link::bimBackgroundLayers(doc_).empty();
    if (background) link::hideBimBackground(bim_->engine());
    const bool changed = ai::bimTake(*bim_, doc_);
    if (background) link::showBimBackground(bim_->engine(), doc_);
    bimSaved_ = changedAt(bim_->workFile());
    if (!changed) return false;
    bimLoaded_ = doc_.bimModel();
    return true;
  } catch (const std::exception& e) {
    print(std::string("BIM: ") + e.what());
    bim_.reset();
    return false;
  }
}

// The library's types and steel sections into the open project, so that each tool lists them beside
// Lapin's own; its furniture is listed by Lapin's window and comes in when picked (link/bim_library.hpp).
void App::loadBimLibrary() {
  if (!library_) library_ = std::make_unique<BimLibrary>();
  libraryLoaded_ = library_->folder();
  try {
    const auto got = link::loadLibrary(bim_->engine(), libraryLoaded_);
    if (got.types || got.profiles)
      print("BIM library: " + std::to_string(got.types) + " types and " + std::to_string(got.profiles) + " steel sections are now in the tools' lists");
    for (auto& f : got.failed) print("BIM library: " + f);
  } catch (const std::exception& e) {
    print(std::string("BIM library: ") + e.what());
  }
  try {
    const bool any = !ai::revitLibraries().empty();
    const std::string has = ai::tellRevitLibraries(bim_->engine());
    if (any && has != revitTold_) print("Revit library: " + (revitTold_ = has));
  } catch (const std::exception&) {  // an add-on without the Revit libraries
  }
}

void App::openRevit(const std::string& path) {
  if (!lapinPage().installed()) return print("Revit files open in BIM mode: open the BIM screen, install its add-on, then open the file again");
  if (!ai::isRevitFamily(path) && ai::revitReader().empty()) return print("This copy of " AK_APP_NAME " has no Revit reader (design-studio-rvt)");
  revitWaiting_ = path;
  setPersona(Persona::Bim);
}

void App::readRevit() {
  const std::string path = std::move(revitWaiting_);
  revitWaiting_.clear();
  lapinPage().hide();  // so that what is being done can be seen
  try {
    std::string report;
    work::run("Reading the Revit file", [&] { report = ai::importRevit(bim_->engine(), path); }, work::Stop::No);
    bimPull();  // the BIM model has its own undo, in this screen
    revitReport_ = report;
  } catch (const std::exception& e) {
    revitReport_ = std::string("The Revit file could not be opened: ") + e.what();
  }
  print(revitReport_);
}

void App::leaveLapin() {
  if (!lapin_ || !lapin_->running()) return;
  if (bim_) try {
      link::runBimLeave(bim_->engine(), doc_);
    } catch (const std::exception& e) {
      print(std::string("BIM: ") + e.what());
    }
  bimPull(true);
  bim::forgetOfferedPlans();  // not taken when the model came back unchanged
  lapin_->hide();
}

void App::lapinFrame() {
  bool save = false, saveAs = false;
  if (ImGui::BeginMainMenuBar()) {
    ImGui::TextUnformatted("BIM");
    if (ImGui::MenuItem("Save")) save = true;
    if (ImGui::MenuItem("Save as...")) saveAs = true;
    if (ImGui::MenuItem("Library...")) {  // download, update or remove it; its items are in the tools' own lists
      if (!library_) library_ = std::make_unique<BimLibrary>();
      library_->offer();
    }
    if (ImGui::MenuItem("Open Revit...") && revitWaiting_.empty()) revitWaiting_ = openFileDialog("Open a Revit project or family", {{"Revit project or family", {"rvt", "rte", "rfa"}}, {"Revit project", {"rvt", "rte"}}, {"Revit family", {"rfa"}}});
    screenTabs(false);
    // The log is behind Lapin here: what was said last is shown in this bar for a while.
    if (log_.size() != bimLogSize_ || (!log_.empty() && log_.back() != bimLogLast_)) {
      bimLogSize_ = log_.size(), bimLogLast_ = log_.empty() ? std::string() : log_.back();
      bimLogAt_ = ImGui::GetTime();
    }
    if (!bimLogLast_.empty() && ImGui::GetTime() - bimLogAt_ < 20.0) {
      ImGui::TextDisabled("|");
      ImGui::TextUnformatted(bimLogLast_.c_str());
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", bimLogLast_.c_str());
    }
    ImGui::EndMainMenuBar();
  }
  auto& page = lapinPage();
  if (persona_ != Persona::Bim || sketchOn_) return page.hide();  // another screen was asked for
  if (save || saveAs) saveDocument(saveAs);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 k = ImGui::GetIO().DisplayFramebufferScale;
  if (!revitReport_.empty()) {
    ImGui::OpenPopup("Revit file");
    ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y / 2}, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal("Revit file", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::PushTextWrapPos(vp->WorkSize.x * 0.6f);
      ImGui::TextUnformatted(revitReport_.c_str());
      ImGui::PopTextWrapPos();
      if (ImGui::Button("OK")) {
        revitReport_.clear();
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
  }
  // A question in front of the program must not end up behind Lapin.
  if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return page.hide();
  if (library_ && library_->shown()) {  // its window too: Lapin's own would cover it
    library_->draw();
    if (library_->revitChanged() && bim_) loadBimLibrary();
    if (library_->shown()) return page.hide();
    if (bim_) loadBimLibrary();  // perhaps updated
  }
  page.show(int(std::lround(vp->WorkPos.x * k.x)), int(std::lround(vp->WorkPos.y * k.y)), int(std::lround(vp->WorkSize.x * k.x)), int(std::lround(vp->WorkSize.y * k.y)));
  if (!page.running()) {
    ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y / 2}, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::Begin("##lapinwait", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextUnformatted(page.trouble().c_str());
    ImGui::End();
    bim_.reset();
    return;
  }
  if (ImGui::GetTime() < bimNext_) return;
  bimNext_ = ImGui::GetTime() + 0.5;
  if (!bimReady()) return;
  if (library_ && library_->folder() != libraryLoaded_) loadBimLibrary();  // installed or removed
  if (!revitWaiting_.empty()) return readRevit();
  // Saved from inside Lapin (Ctrl+S there): the file is saved along with it, as the Save above does, or asks for its name.
  if (changedAt(bim_->workFile()) != bimSaved_) {
    bimSaved_ = changedAt(bim_->workFile());
    saveDocument(false);
  }
}

}  // namespace ak::app
