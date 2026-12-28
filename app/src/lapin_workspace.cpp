// The BIM screen when Lapin is there to be it, and the BIM model going between it and the open file.
// The file holds the model (Document::bimModel). Lapin works on a copy of its own in the temporary
// folder; what it holds is taken back on leaving the screen, on saving and on closing.
#include <cstdlib>
#include "app.hpp"

#include "bim_addon.hpp"
#include "bim_library_panel.hpp"
#include "file_dialog.hpp"
#include "lapin_screen.hpp"

#include <akriti/ai/bim.hpp>
#include <akriti/ai/revit.hpp>
#include <akriti/bim_plans.hpp>
#include <akriti/link/bim_families.hpp>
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

LapinScreen& App::lapinPage() {
  if (!lapin_) {
    void* hwnd = nullptr;
#if defined(_WIN32)
    hwnd = glfwGetWin32Window(window_);
#endif
    lapin_ = std::make_unique<LapinScreen>(hwnd);
    link::setLapinHooks([this] { return bimReady() ? lapin_->enginePort() : 0; }, [this] { bimPull(); });
  }
  return *lapin_;
}

// Lapin is up and holds this file's BIM model.
bool App::bimReady() {
  // Temporary, for pictures only: a headless Lapin takes the place of the Windows BIM screen.
  if (const char* e = std::getenv("SHILPI_DEMO_PORT")) {
    if (!bim_) bim_ = std::make_unique<link::BimSync>(link::LapinEngine::connect(std::atoi(e)), "/tmp/demo/model.lapin");
    return true;
  }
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
      const auto file = (fs::temp_directory_path() / ("shilpi-bim-" + std::to_string(rd())) / "model.lapin").u8string();
      bim_ = std::make_unique<link::BimSync>(std::move(engine), std::string(file.begin(), file.end()));
      bimProject_ = 0;
    }
    if (bimProject_ != project_ || bimLoaded_ != doc_.bimModel()) {
      bim_->load(doc_.bimModel().get());
      bimProject_ = project_, bimLoaded_ = doc_.bimModel(), bimSaved_ = changedAt(bim_->workFile());
      link::runBimOpen(bim_->engine(), doc_);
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

bool App::bimPull() {
  if (!bim_ || bimProject_ != project_ || bimLoaded_ != doc_.bimModel() || !lapin_ || !lapin_->running()) return false;
  try {
    const bool changed = ai::bimTake(*bim_, doc_);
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

std::string App::addLibraryItem(const link::LibraryItem& item, bool& placing) {
  if (!bimReady()) return "BIM is still starting. Try again in a moment.";
  try {
    const auto added = link::addFromLibrary(bim_->engine(), libraryPanel_->folder(), item);
    placing = added.placing;
    print(added.said);
    return added.said;
  } catch (const std::exception& e) {
    return std::string("It could not be added: ") + e.what();
  }
}

void App::openRevit(const std::string& path) {
  if (!lapinPage().installed()) return print("Revit files open in BIM mode: open the BIM screen, install its add-on, then open the file again");
  if (ai::revitReader().empty()) return print("This copy of " AK_APP_NAME " has no Revit reader (shilpi-rvt)");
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
  bimPull();
  bim::forgetOfferedPlans();  // not taken when the model came back unchanged
  lapin_->hide();
}

void App::lapinFrame() {
  bool save = false, saveAs = false;
  if (ImGui::BeginMainMenuBar()) {
    ImGui::TextUnformatted("BIM");
    if (ImGui::MenuItem("Save")) save = true;
    if (ImGui::MenuItem("Save as...")) saveAs = true;
    if (ImGui::MenuItem("Library...", nullptr, libraryPanel_ && libraryPanel_->shown())) {
      // Installed: its panel beside Lapin's window. Not yet: the window that gets it.
      if (!library_) library_ = std::make_unique<BimLibrary>();
      if (!libraryPanel_) libraryPanel_ = std::make_unique<BimLibraryPanel>();
      const std::string folder = library_->folder();
      if (folder.empty()) library_->offer(), libraryPanel_->close();
      else if (libraryPanel_->shown()) libraryPanel_->close();
      else libraryPanel_->open(folder);
    }
    if (ImGui::MenuItem("Open Revit...") && revitWaiting_.empty()) revitWaiting_ = openFileDialog("Open a Revit project", {{"Revit project", {"rvt", "rte"}}});
    screenTabs(false);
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
    if (library_->shown()) return page.hide();
    if (libraryPanel_ && libraryPanel_->shown()) {  // installed again or removed: read it again
      if (library_->folder().empty()) libraryPanel_->close();
      else libraryPanel_->open(library_->folder());
    }
  }
  float taken = 0;  // the library's panel, at the right edge
  if (libraryPanel_ && libraryPanel_->shown() && page.running()) {
    bool placing = false;
    const auto frame = libraryPanel_->draw(vp, [&](const link::LibraryItem& item) { return addLibraryItem(item, placing); });
    taken = frame.width;
    if (placing) page.giveKeys();  // Esc and the tool's own keys
    else if (frame.clicked) page.takeKeys();
    if (frame.manage && library_) library_->offer();
  }
  page.show(int(std::lround(vp->WorkPos.x * k.x)), int(std::lround(vp->WorkPos.y * k.y)), int(std::lround((vp->WorkSize.x - taken) * k.x)), int(std::lround(vp->WorkSize.y * k.y)));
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
  if (!revitWaiting_.empty()) return readRevit();
  // Saved from inside Lapin (Ctrl+S there): a .ish is saved along with it.
  if (changedAt(bim_->workFile()) != bimSaved_ && bimPull() && currentPath_.size() > 4 && currentPath_.compare(currentPath_.size() - 4, 4, ".ish") == 0)
    saveDocument(false);
}

}  // namespace ak::app
