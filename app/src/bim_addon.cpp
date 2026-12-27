#include "bim_addon.hpp"

#include "file_dialog.hpp"
#include "settings.hpp"

#include <imgui.h>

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

#if defined(_WIN32)

namespace fs = std::filesystem;

namespace {
// One thing that can be got: where it is published, and how it is told from another zip.
struct Package {
  const char* url;     // published with Shilpi's releases, under a tag of its own so that it can change without a new Shilpi
  const char* folder;  // its folder, in the settings folder when downloaded
  const char* marker;  // a file that is always in it
  const char* what;
};
constexpr Package kAddon{"https://github.com/namsambrave98-cpu/shilpi-releases/releases/download/bim-addon/Shilpi-BIM-win-x64.zip",
                         "bim", "Lapin/Lapin.exe", "add-on"};
constexpr Package kLibrary{"https://github.com/namsambrave98-cpu/shilpi-releases/releases/download/bim-library/Shilpi-BIM-library.zip",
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

// The library as it is on this PC: the downloaded one first, else the one its own setup put beside Shilpi.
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

BimAddon::BimAddon() : job_(std::make_unique<PackageJob>()) {}
BimAddon::~BimAddon() = default;

bool BimAddon::draw() {
  const bool installed = job_->finished();
  if (!shown_) return installed;
  if (ImGui::Begin("Full BIM", &shown_, kOfferFlags)) {
    ImGui::TextUnformatted("The full BIM screen is an add-on (Lapin, free and open source).");
    offerPackage(*job_, kAddon, "The BIM add-on");
  }
  ImGui::End();
  return installed;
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
      ImGui::TextUnformatted("Types: in BIM, Manage > Project settings > Type packs > Import types.");
      ImGui::TextUnformatted("Models: bring a .glb in from the models folder; index.json there lists each licence.");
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
  }
  ImGui::End();
}

#else

struct PackageJob {};
BimAddon::BimAddon() = default;
BimAddon::~BimAddon() = default;
bool BimAddon::draw() { return false; }
BimLibrary::BimLibrary() = default;
BimLibrary::~BimLibrary() = default;
void BimLibrary::draw() {}

#endif

}  // namespace ak::app
