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
#include <iterator>
#include <thread>
#endif

namespace ak::app {

#if defined(_WIN32)

namespace fs = std::filesystem;

namespace {
// Published with Shilpi's releases, under a tag of its own so that it can change without a new Shilpi.
constexpr const char* kUrl = "https://github.com/namsambrave98-cpu/shilpi-releases/releases/download/bim-addon/Shilpi-BIM-win-x64.zip";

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
std::string unpack(const fs::path& zip) {
  const fs::path root = settingsFolder() / "bim", fresh = settingsFolder() / "bim-new";
  std::error_code ec;
  fs::remove_all(fresh, ec);
  fs::create_directories(fresh, ec);
  const std::atomic<bool> never{false};
  if (!tool(L"tar.exe", L"-xf \"" + zip.wstring() + L"\" -C \"" + fresh.wstring() + L"\"", never) || !fs::exists(fresh / "Lapin" / "Lapin.exe", ec))
    return "that file is not the BIM add-on";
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
          std::error_code none;
          fs::create_directories(settingsFolder(), none);
          const fs::path file = settingsFolder() / "bim-download.zip", sum = settingsFolder() / "bim-download.sha256";
          if (!fetch(std::string(kUrl) + ".sha256", sum, stop)) return "it is not published for download yet; use a zip file";
          const std::string expected = readAll(sum);
          if (!fetch(kUrl, file, stop)) return "the download did not finish";
          if (expected.size() < 64 || ai::sha256Hex(readAll(file)) != expected.substr(0, 64)) return "the download did not match its checksum";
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
