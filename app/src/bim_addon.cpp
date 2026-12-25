#include "bim_addon.hpp"

#include "file_dialog.hpp"
#include "settings.hpp"

#include <imgui.h>

#if defined(_WIN32)
#include <akriti/ai/update.hpp>

#include <windows.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <thread>
#endif

namespace ak::app {

#if defined(_WIN32)

namespace fs = std::filesystem;

namespace {
// Published with Shilpi's releases, under a tag of its own so that it can change without a new Shilpi.
constexpr const char* kUrl = "https://github.com/namsambrave98-cpu/shilpi-releases/releases/download/bim-addon/Shilpi-BIM-win-x64.zip";

// Windows' own tar.exe reads zip files. Unpacked aside first, so that a broken one leaves nothing half done.
std::string unpack(const fs::path& zip) {
  const fs::path root = settingsFolder() / "bim", fresh = settingsFolder() / "bim-new";
  std::error_code ec;
  fs::remove_all(fresh, ec);
  fs::create_directories(fresh, ec);
  wchar_t system[MAX_PATH];
  GetSystemDirectoryW(system, MAX_PATH);
  std::wstring line = L"\"" + (fs::path(system) / "tar.exe").wstring() + L"\" -xf \"" + zip.wstring() + L"\" -C \"" + fresh.wstring() + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return "Windows could not unpack the file";
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  if (code != 0 || !fs::exists(fresh / "Lapin" / "Lapin.exe", ec)) return "that file is not the BIM add-on";
  fs::remove_all(root, ec);
  fs::rename(fresh, root, ec);
  return ec ? "the add-on could not be put in place; close Lapin and try again" : "";
}
}  // namespace

struct BimAddon::Job {
  std::thread thread;
  std::atomic<bool> stop{false}, done{false};
  std::string error;  // read once `done`
  bool busy = false;

  ~Job() { end(); }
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
};

BimAddon::BimAddon() : job_(std::make_unique<Job>()) {}
BimAddon::~BimAddon() = default;

bool BimAddon::draw() {
  Job& j = *job_;
  bool installed = false;
  if (j.busy && j.done) {
    j.thread.join();
    j.busy = false, j.done = false;
    installed = j.error.empty();
  }
  if (!shown_) return installed;
  if (ImGui::Begin("Full BIM", &shown_, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::TextUnformatted("The full BIM screen is an add-on (Lapin, free and open source).");
    if (j.busy) {
      ImGui::TextUnformatted("Getting it ready...");
    } else {
      if (ImGui::Button("Download and install"))
        j.start([](const std::atomic<bool>& stop) -> std::string {
          const auto sum = ai::httpGetFollowing(std::string(kUrl) + ".sha256", stop);
          if (sum.status != 200 || sum.body.size() < 64) return "it is not published for download yet; use a zip file";
          const auto zip = ai::httpGetFollowing(kUrl, stop);
          if (zip.status != 200) return "the download did not finish";
          if (ai::sha256Hex(zip.body) != sum.body.substr(0, 64)) return "the download did not match its checksum";
          const fs::path file = settingsFolder() / "bim-download.zip";
          {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out.write(zip.body.data(), std::streamsize(zip.body.size()));
            if (!out) return "the download could not be saved";
          }
          const std::string why = unpack(file);
          std::error_code ec;
          fs::remove(file, ec);
          return why;
        });
      ImGui::SameLine();
      if (ImGui::Button("Install from a zip file...")) {
        const std::string picked = openFileDialog("The BIM add-on", {{"Zip files", {"zip"}}});
        if (!picked.empty()) j.start([picked](const std::atomic<bool>&) { return unpack(fs::u8path(picked)); });
      }
      if (!j.error.empty()) ImGui::TextWrapped("Could not install: %s.", j.error.c_str());
    }
  }
  ImGui::End();
  return installed;
}

#else

struct BimAddon::Job {};
BimAddon::BimAddon() = default;
BimAddon::~BimAddon() = default;
bool BimAddon::draw() { return false; }

#endif

}  // namespace ak::app
