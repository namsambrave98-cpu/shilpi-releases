#include "bim_addon.hpp"

#include "file_dialog.hpp"
#include "settings.hpp"

#include <akriti/ai/revit.hpp>

#include <imgui.h>

#include <algorithm>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <akriti/ai/update.hpp>

#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#endif

namespace ak::app {

namespace {
// Revit's own libraries, or any folder of families: added, found on this PC, and taken off. True when the list changed.
bool revitLibraries() {
  static std::string wrong;
  static std::vector<std::string> added, found;
  static double read = -10;
  if (ImGui::GetTime() - read > 2) added = ai::revitLibraries(), found = ai::foundRevitLibraries(), read = ImGui::GetTime();
  bool changed = false;
  const auto done = [&](std::string why) { wrong = std::move(why), changed = wrong.empty(), read = -10; };
  ImGui::SeparatorText("Revit libraries");
  ImGui::TextUnformatted("Folders of Revit families (.rfa) and templates (.rte), such as Revit's library for India or the US.");
  ImGui::TextUnformatted("In BIM they are in the type lists and under Studio > Revit library. A family is read when you pick it.");
  for (std::size_t i = 0; i < added.size(); ++i) {
    ImGui::PushID(int(i));
    if (ImGui::SmallButton("Remove")) done(ai::removeRevitLibrary(added[i]));
    ImGui::SameLine();
    ImGui::TextUnformatted(added[i].c_str());
    ImGui::PopID();
  }
  for (std::size_t i = 0; i < found.size(); ++i) {
    ImGui::PushID(int(1000 + i));
    if (ImGui::SmallButton("Add")) done(ai::addRevitLibrary(found[i]));
    ImGui::SameLine();
    ImGui::Text("Found on this PC: %s", found[i].c_str());
    ImGui::PopID();
  }
  if (ImGui::Button("Add a folder...")) {
    const std::string picked = folderDialog("A folder of Revit families");
    if (!picked.empty()) done(ai::addRevitLibrary(picked));
  }
  ImGui::TextDisabled("Families saved by Revit 2020 or later. The files stay where they are.");
  if (!wrong.empty()) ImGui::TextWrapped("Could not change it: %s.", wrong.c_str());
  return changed;
}
}  // namespace

#if defined(_WIN32)

namespace fs = std::filesystem;

namespace {
// The library: where it is published, and how it is told from another zip.
struct Package {
  const char* url;     // a file of the release this version of Design Studio came from
  const char* folder;  // its folder, in the settings folder when downloaded
  const char* marker;  // a file that is always in it
  const char* what;
};
constexpr Package kLibrary{"https://github.com/namsambrave98-cpu/shilpi-releases/releases/download/v" AKRITI_APP_VERSION
                           "/Design-Studio-BIM-library.zip",
                           "bim-library", "CREDITS.md", "library"};

// Runs one of Windows' own tools (System32) without a window; false unless it ends well.
bool tool(const wchar_t* name, const std::wstring& arguments, const std::atomic<bool>& stop) {
  wchar_t system[MAX_PATH];
  GetSystemDirectoryW(system, MAX_PATH);
  std::wstring line = L"\"" + (fs::path(system) / name).wstring() + L"\" " + arguments;
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
  while (WaitForSingleObject(pi.hProcess, 200) == WAIT_TIMEOUT)
    if (stop) TerminateProcess(pi.hProcess, 1);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return code == 0;
}

// curl.exe, not the updater's download, which stops at 128 MB.
bool fetch(const std::string& url, const fs::path& to, const std::atomic<bool>& stop) {
  return tool(L"curl.exe", L"-fsSL --proto =https --proto-redir =https -o \"" + to.wstring() + L"\" " + std::wstring(url.begin(), url.end()), stop);
}

std::string readAll(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Windows' tar.exe reads zip files. Unpacked aside first, so that a broken one leaves nothing half done.
std::string unpack(const Package& p, const fs::path& zip) {
  const fs::path root = settingsFolder() / p.folder, fresh = settingsFolder() / (std::string(p.folder) + "-new");
  std::error_code ec;
  fs::remove_all(fresh, ec);
  fs::create_directories(fresh, ec);
  const std::atomic<bool> never{false};
  if (!tool(L"tar.exe", L"-xf \"" + zip.wstring() + L"\" -C \"" + fresh.wstring() + L"\"", never) || !fs::exists(fresh / p.marker, ec))
    return std::string("that file is not the BIM ") + p.what;
  fs::remove_all(root, ec);
  fs::rename(fresh, root, ec);
  return ec ? std::string("the ") + p.what + " could not be put in place; close Lapin and try again" : "";
}

std::string download(const Package& p, const std::atomic<bool>& stop) {
  std::error_code none;
  fs::create_directories(settingsFolder(), none);
  const fs::path file = settingsFolder() / (std::string(p.folder) + "-download.zip"), sum = settingsFolder() / (std::string(p.folder) + "-download.sha256");
  if (!fetch(std::string(p.url) + ".sha256", sum, stop)) return "it is not published for download yet; use a zip file";
  const std::string expected = readAll(sum);
  if (!fetch(p.url, file, stop)) return "the download did not finish";
  if (expected.size() < 64 || ai::sha256Hex(readAll(file)) != expected.substr(0, 64)) return "the download did not match its checksum";
  const std::string why = unpack(p, file);
  std::error_code ec;
  fs::remove(file, ec);
  return why;
}

// The library as it is on this PC: the downloaded one first, else the one its own setup put beside Design Studio.
fs::path libraryFolder() {
  std::error_code ec;
  for (const fs::path& root : {settingsFolder() / "bim-library", programFolder().parent_path() / "bim-library", programFolder() / "bim-library"})
    if (fs::exists(root / kLibrary.marker, ec)) return root;
  return {};
}
}  // namespace

struct PackageJob {
  std::thread thread;
  std::atomic<bool> stop{false}, done{false};
  std::string error;  // read once `done`
  bool busy = false;

  ~PackageJob() { end(); }
  void end() {
    stop = true;
    if (thread.joinable()) thread.join();
    stop = false, done = false, busy = false;
  }
  template <class F>
  void start(F f) {
    end();
    error.clear();
    busy = true;
    thread = std::thread([this, f] {
      try {
        error = f(stop);
      } catch (const std::exception& e) {
        error = e.what();
      }
      done = true;
    });
  }
  // True once, when a job has just ended well.
  bool finished() {
    if (!busy || !done) return false;
    thread.join();
    busy = false, done = false;
    return error.empty();
  }
};

namespace {
// The two ways in, and what went wrong with the last try.
void offerPackage(PackageJob& j, const Package& p, const char* title) {
  if (j.busy) {
    ImGui::TextUnformatted("Getting it ready...");
    return;
  }
  if (ImGui::Button("Download and install"))
    j.start([&p](const std::atomic<bool>& stop) { return download(p, stop); });
  ImGui::SameLine();
  if (ImGui::Button("Install from a zip file...")) {
    const std::string picked = openFileDialog(title, {{"Zip files", {"zip"}}});
    if (!picked.empty()) j.start([&p, picked](const std::atomic<bool>&) { return unpack(p, fs::u8path(picked)); });
  }
  if (!j.error.empty()) ImGui::TextWrapped("Could not install: %s.", j.error.c_str());
}

constexpr ImGuiWindowFlags kOfferFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
}  // namespace

std::string BimLibrary::folder() const {
  if (job_->busy) return {};
  const std::u8string where = libraryFolder().u8string();
  return {where.begin(), where.end()};
}

void BimAddon::draw() {
  if (!shown_) return;
  if (ImGui::Begin("Full BIM", &shown_, kOfferFlags)) {
    ImGui::TextUnformatted("The full BIM screen (Lapin, free and open source) was left out when Design Studio was installed.");
    ImGui::TextUnformatted("To add it, close Design Studio, run its setup again and tick BIM.");
  }
  ImGui::End();
}

BimLibrary::BimLibrary() : job_(std::make_unique<PackageJob>()) {}
BimLibrary::~BimLibrary() = default;

void BimLibrary::draw() {
  job_->finished();
  if (!shown_) return;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y / 2}, ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("BIM library", &shown_, kOfferFlags)) {
    ImGui::TextUnformatted("Ready-made types, pipe and electrical parts, fixtures and furniture. Optional.");
    const fs::path root = job_->busy ? fs::path() : libraryFolder();
    if (!root.empty()) {
      ImGui::Separator();
      const std::u8string where = root.u8string();
      ImGui::Text("Installed in %s", reinterpret_cast<const char*>(where.c_str()));
      ImGui::TextUnformatted("In BIM, its items are in each tool's own type list.");
      if (ImGui::Button("Open its folder")) ShellExecuteW(nullptr, L"open", root.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      if (root == settingsFolder() / "bim-library") {
        ImGui::SameLine();
        if (ImGui::Button("Remove")) {
          std::error_code ec;
          fs::remove_all(root, ec);
          job_->error = ec ? "some files are in use; close them and try again" : "";
        }
      } else {
        ImGui::TextUnformatted("It came from its own setup: remove it in Windows Settings > Apps.");
      }
      ImGui::Separator();
      ImGui::TextUnformatted("Get it again, for a newer one:");
    }
    offerPackage(*job_, kLibrary, "The BIM library");
    if (revitLibraries()) revitChanged_ = true;
  }
  ImGui::End();
}

#else

struct PackageJob {};
void BimAddon::draw() {}
BimLibrary::BimLibrary() = default;
BimLibrary::~BimLibrary() = default;
void BimLibrary::draw() {
  if (!shown_) return;
  if (ImGui::Begin("BIM library", &shown_, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings) && revitLibraries()) revitChanged_ = true;
  ImGui::End();
}
std::string BimLibrary::folder() const { return {}; }

#endif

}  // namespace ak::app
