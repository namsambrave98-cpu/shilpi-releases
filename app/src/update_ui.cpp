#include "update_ui.hpp"

#include "settings.hpp"

#include <akriti/ai/update.hpp>

#include <imgui.h>

#include <atomic>
#include <cfloat>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#endif

#ifndef AKRITI_APP_VERSION
#define AKRITI_APP_VERSION "0.0.0"
#endif
#ifndef AKRITI_UPDATE_URL
#define AKRITI_UPDATE_URL ""
#endif

namespace ak::app {

namespace fs = std::filesystem;

struct Updates::Job {
  enum What { Look, Fetch } what = Look;
  std::atomic<bool> stop{false}, done{false};
  std::string error;
  ai::UpdateInfo info;
  fs::path file;
};

namespace {
long long today() {
  return std::chrono::duration_cast<std::chrono::hours>(std::chrono::system_clock::now().time_since_epoch()).count() / 24;
}
// A setup.exe made these folders, so it can also update them.
bool installedCopy() {
  std::error_code ec;
  return fs::exists(programFolder().parent_path() / "Uninstall.exe", ec);
}
}  // namespace

Updates::Updates() : url_(AKRITI_UPDATE_URL) {
  // For trying updates out: another address, only on this very computer.
  if (const char* e = std::getenv("AKRITI_UPDATE_URL"); e && ai::isThisComputer(e)) url_ = e;
  std::ifstream f(settingsFolder() / "updates.txt");
  for (std::string line; std::getline(f, line);) {
    if (line == "atstart=0") atStart_ = false;
    if (line.rfind("lastday=", 0) == 0) lastDay_ = std::atoll(line.c_str() + 8);
  }
}

void Updates::save() const {
  std::ofstream f(settingsFolder() / "updates.txt", std::ios::trunc);
  f << "atstart=" << (atStart_ ? 1 : 0) << "\nlastday=" << lastDay_ << '\n';
}

void Updates::look() {
  if (url_.empty() || (job_ && !job_->done)) return;
  job_ = std::make_shared<Job>();
  lastDay_ = today();
  save();
  std::thread([job = job_, url = url_] {
    job->error = ai::checkForUpdate(url, job->stop, job->info);
    job->done = true;
  }).detach();
}

void Updates::fetch() {
  if (!job_ || !job_->done) return;
  auto next = std::make_shared<Job>();
  next->what = Job::Fetch;
  next->info = job_->info;
  job_ = next;
  std::thread([job = job_, folder = settingsFolder() / "updates"] {
    job->error = ai::downloadUpdate(job->info, folder, job->stop, job->file);
    job->done = true;
  }).detach();
}

void Updates::checkAtStart() {
  if (atStart_ && today() != lastDay_) look();
}

void Updates::open() {
  show_ = manual_ = true;
  if (!job_ || (job_->done && job_->what == Job::Look)) look();
}

void Updates::draw(const std::function<void()>& restart) {
  // A check made at start stays quiet unless it found something.
  if (!show_ && !manual_ && job_ && job_->done && job_->what == Job::Look && job_->error.empty() &&
      ai::newerVersion(job_->info.version, AKRITI_APP_VERSION)) {
    show_ = true;
    manual_ = true;  // once
  }
  if (!show_) return;
  const float s = ImGui::GetFontSize() / 13.0f;
  ImGui::SetNextWindowSizeConstraints({380 * s, 0}, {380 * s, FLT_MAX});
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("Updates", &show_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("You have Design Studio %s.", AKRITI_APP_VERSION);
    if (url_.empty()) {
      ImGui::TextWrapped("This copy has no update address yet, so it cannot look for newer versions.");
    } else if (!job_) {
      if (ImGui::Button("Check now")) look();
    } else if (!job_->done) {
      ImGui::TextUnformatted(job_->what == Job::Look ? "Looking for a newer version..." : "Downloading the new version...");
    } else if (!job_->error.empty()) {
      ImGui::TextWrapped("%s: %s.", job_->what == Job::Look ? "Could not check" : "Could not download", job_->error.c_str());
      if (ImGui::Button("Try again")) job_.reset(), look();
    } else if (job_->what == Job::Look && !ai::newerVersion(job_->info.version, AKRITI_APP_VERSION)) {
      ImGui::TextUnformatted("That is the newest version.");
      if (ImGui::Button("Check again")) job_.reset(), look();
    } else {
      ImGui::Text("Design Studio %s is ready.", job_->info.version.c_str());
      if (!job_->info.notes.empty()) {
        ImGui::Separator();
        ImGui::TextWrapped("%s", job_->info.notes.c_str());
        ImGui::Separator();
      }
      if (!installedCopy()) {
        ImGui::TextWrapped("This copy was not installed by the setup program. Run the new setup.exe once, and later updates install from here.");
      } else if (job_->what == Job::Look) {
        if (ImGui::Button("Download")) fetch();
      } else {
        ImGui::TextWrapped("Downloaded. Design Studio will ask about unsaved work, close, update and open again.");
        if (ImGui::Button("Update and restart")) restart();
      }
    }
    ImGui::Separator();
    if (ImGui::Checkbox("Check when Design Studio starts (once a day)", &atStart_)) save();
  }
  ImGui::End();
}

void Updates::launchIfArmed() {
  if (!armed_ || !job_ || !job_->done || job_->file.empty()) return;
#if defined(_WIN32)
  std::wstring line = L"\"" + job_->file.wstring() + L"\" /UPDATE";
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (CreateProcessW(job_->file.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
#endif
}

}  // namespace ak::app
