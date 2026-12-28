#include <akriti/trace.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ak::trace {

namespace {
struct State {
  std::mutex lock;
  std::condition_variable wake;
  std::ofstream file;
  std::chrono::steady_clock::time_point start;
  std::map<int, std::pair<double, std::string>> busy;  // steps under way
  int next = 0;
  bool open = false;
  double beat = -1;
  std::string doing;
  std::thread watch;
  double now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); }
  void line(const std::string& t) {
    if (!open) return;
    char at[24];
    std::snprintf(at, sizeof at, "%9.3f s  ", now());
    file << at << t << std::endl;  // each line reaches the disk, whatever happens next
  }
};
State& state() {
  static State* s = new State;  // never taken away: threads may still write while the program ends
  return *s;
}
}  // namespace

// A log that does not end with the program closing tells of a fault, a hang or a computer switched off. It is
// kept as crash-log-<date>-<time>.txt, which later starts do not push out: the last twenty of them stay.
void keepUnfinished(const std::filesystem::path& log) {
  namespace fs = std::filesystem;
  try {
    std::string line, last;
    {
      std::ifstream in(log);
      while (std::getline(in, line)) {
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() > 13) last = line.substr(13);            // without the time in front
      }
    }
    if (last.empty() || last == "closed" || last == "closed by force stop") return;
    const auto ago = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - fs::last_write_time(log));
    const std::time_t when = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now() - ago);
    char at[32] = "";
    if (const std::tm* t = std::localtime(&when)) std::strftime(at, sizeof at, "%Y%m%d-%H%M%S", t);
    fs::copy_file(log, log.parent_path() / ("crash-log-" + std::string(at) + ".txt"), fs::copy_options::overwrite_existing);
    std::vector<fs::path> kept;
    for (const auto& f : fs::directory_iterator(log.parent_path()))
      if (f.path().filename().string().rfind("crash-log-", 0) == 0) kept.push_back(f.path());
    std::sort(kept.begin(), kept.end());
    for (std::size_t i = 0; i + 20 < kept.size(); ++i) fs::remove(kept[i]);
  } catch (const std::exception&) {              // a log is never a reason not to start
  }
}

void open(const std::filesystem::path& p) {
  auto& s = state();
  std::lock_guard g(s.lock);
  if (s.open) return;
  s.start = std::chrono::steady_clock::now();
  std::error_code e;
  std::filesystem::create_directories(p.parent_path(), e);
  // The logs of the last runs stay beside it: startup-log-1.txt is the run before this one.
  auto old = [&](int n) { return p.parent_path() / (p.stem().string() + "-" + std::to_string(n) + p.extension().string()); };
  std::error_code none;
  if (std::filesystem::exists(p, none)) {
    std::filesystem::remove(old(8), none);
    for (int n = 7; n > 0; --n) std::filesystem::rename(old(n), old(n + 1), none);
    std::filesystem::rename(p, old(1), none);
    if (!none) keepUnfinished(old(1));          // else another copy that is open has it
  }
  // Another Akriti that is open now holds its log: this one gets a name of its own.
  std::filesystem::path mine = p;
  if (std::filesystem::exists(p, none)) mine = p.parent_path() / (p.stem().string() + "-second-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count() / 1000000000 % 100000) + p.extension().string());
  s.file.open(mine, std::ios::trunc);
  s.open = s.file.good();
  if (!s.open) return;
  s.watch = std::thread([] {
    auto& s = state();
    std::unique_lock g(s.lock);
    double wait = 3, stood = -1;
    while (true) {
      s.wake.wait_for(g, std::chrono::duration<double>(wait));
      if (s.beat >= 0 && s.busy.empty()) {
        // Drawing has begun: only gaps count now.
        wait = 5;
        if (s.now() - s.beat < 5) {
          if (stood >= 0) s.line("the screen goes on again");
          stood = -1;
        } else if (stood < 0 || s.now() - stood > std::max(10.0, (s.now() - s.beat) / 2)) {
          stood = s.now();
          s.line("the screen has stood still for " + std::to_string(int(s.now() - s.beat)) + " s" + (s.doing.empty() ? "" : ", last command: " + s.doing));
        }
        continue;
      }
      wait = std::min(wait * 1.5, 30.0);
      for (auto& [id, b] : s.busy)
        if (s.now() - b.first > 2) s.line("still busy with: " + b.second + " (" + std::to_string(int(s.now() - b.first)) + " s so far)");
    }
  });
  s.watch.detach();
}

void note(const std::string& what) {
  auto& s = state();
  std::lock_guard g(s.lock);
  s.line(what);
}

void beat(const std::string& doing) {
  auto& s = state();
  std::lock_guard g(s.lock);
  s.beat = s.now(), s.doing = doing;
}

Step::Step(std::string what) : what_(std::move(what)) {
  auto& s = state();
  std::lock_guard g(s.lock);
  if (!s.open) return;
  id_ = s.next++, from_ = s.now();
  s.busy[id_] = {from_, what_};
  s.line(what_ + " ...");
}

Step::~Step() {
  auto& s = state();
  std::lock_guard g(s.lock);
  if (id_ < 0) return;
  s.busy.erase(id_);
  s.line(what_ + " took " + std::to_string(int((s.now() - from_) * 1000)) + " ms");
}

namespace {
struct Part { double sum = 0, longest = 0; int times = 0; };
std::map<std::string, Part>& parts() {
  static auto* p = new std::map<std::string, Part>;
  return *p;
}
}  // namespace
bool Timer::on() {
  static const bool wanted = std::getenv("AKRITI_TIMES") != nullptr;
  return wanted;
}
double Timer::now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void Timer::took(const char* part, double ms) {
  auto& p = parts()[part];
  p.sum += ms, p.longest = std::max(p.longest, ms), ++p.times;
}
void Timer::picture() {
  if (!on()) return;
  static double since = now();
  static int pictures = 0;
  ++pictures;
  const double t = now();
  if (t - since < 2000) return;
  std::fprintf(stderr, "TIMES %d pictures in %.1f s\n", pictures, (t - since) / 1000);
  for (auto& [name, p] : parts()) std::fprintf(stderr, "TIMES   %-28s %8.2f ms a picture, longest %8.2f, %.1f times\n", name.c_str(), p.sum / pictures, p.longest, double(p.times) / pictures);
  parts().clear(), pictures = 0, since = t;
}

}  // namespace ak::trace
