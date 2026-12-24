#include <akriti/ai/batch.hpp>

#include <akriti/ai/child.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <mutex>
#include <ostream>
#include <set>
#include <stdexcept>
#include <thread>

namespace ak::ai {

namespace fs = std::filesystem;

namespace {

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) {
  const auto s = p.u8string();
  return {s.begin(), s.end()};
}
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
// The same file, whether it is there or not.
std::string key(const std::string& p) {
  std::error_code ec;
  fs::path f = fs::weakly_canonical(fs::absolute(u8(p), ec), ec);
  std::string s = str(f);
#if defined(_WIN32) || defined(__APPLE__)
  s = lower(s);
#endif
  return s;
}

// * any run of characters, ? any one.
bool matches(const std::string& pattern, const std::string& name) {
  std::size_t p = 0, n = 0, star = std::string::npos, back = 0;
  while (n < name.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) ++p, ++n;
    else if (p < pattern.size() && pattern[p] == '*') star = p++, back = n;
    else if (star != std::string::npos) p = star + 1, n = ++back;
    else return false;
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

}  // namespace

std::vector<std::string> expandFiles(const std::vector<std::string>& names) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  auto add = [&](const std::string& f) {
    if (seen.insert(key(f)).second) out.push_back(f);
  };
  for (auto& n : names) {
    const fs::path p = u8(n);
    const std::string leaf = str(p.filename());
    std::error_code ec;
    // A file whose own name has these characters is just that file.
    if (leaf.find_first_of("*?") == std::string::npos || fs::exists(p, ec)) {
      if (!fs::is_regular_file(p, ec)) throw std::runtime_error("there is no file " + n);
      add(n);
      continue;
    }
    const fs::path folder = p.has_parent_path() ? p.parent_path() : fs::path(".");
    std::vector<std::string> found;
    std::string want = leaf;
#if defined(_WIN32)
    want = lower(want);
#endif
    for (auto& e : fs::directory_iterator(folder, ec)) {
      std::string name = str(e.path().filename());
#if defined(_WIN32)
      name = lower(name);
#endif
      if (e.is_regular_file(ec) && matches(want, name)) found.push_back(str(p.has_parent_path() ? e.path() : e.path().filename()));
    }
    if (found.empty()) throw std::runtime_error("no file matches " + n);
    std::sort(found.begin(), found.end());
    for (auto& f : found) add(f);
  }
  return out;
}

std::vector<BatchJob> planBatch(const BatchOptions& o) {
  std::error_code ec;
  if (!fs::is_regular_file(u8(o.script), ec)) throw std::runtime_error("there is no script " + o.script);
  const auto files = expandFiles(o.files);
  if (files.empty()) throw std::runtime_error("no files to work on");
  std::set<std::string> inputs, outputs;
  for (auto& f : files) inputs.insert(key(f));
  std::vector<BatchJob> jobs;
  for (auto& f : files) {
    BatchJob j{f, {}};
    const fs::path in = u8(f);
    const fs::path folder = o.out.empty() ? in.parent_path() : u8(o.out);
    std::vector<std::string> endings = o.to;
    // A folder and no ending: the same files, changed, over there.
    if (endings.empty() && !o.out.empty()) endings.push_back(str(in.extension()));
    for (auto e : endings) {
      if (!e.empty() && e.front() == '.') e.erase(0, 1);
      if (e.empty()) throw std::runtime_error("--to takes an ending such as step or png");
      const std::string to = str(folder / (str(in.stem()) + "." + e));
      const std::string k = key(to);
      if (!outputs.insert(k).second) throw std::runtime_error("two files would both be written to " + to);
      if (!o.overwrite && (inputs.count(k) || fs::exists(u8(to), ec)))
        throw std::runtime_error(to + " is there already; --overwrite replaces it, --out writes elsewhere");
      if (inputs.count(k) && k != key(f)) throw std::runtime_error(to + " is another of the files to work on");
      j.out.push_back(to);
    }
    jobs.push_back(std::move(j));
  }
  return jobs;
}

std::vector<BatchResult> runBatch(const std::vector<BatchJob>& jobs, int atOnce, bool keepGoing,
                                  const std::function<BatchResult(const BatchJob&)>& one,
                                  const std::function<void(const BatchJob&, const BatchResult&)>& told) {
  std::vector<BatchResult> results(jobs.size());
  std::atomic<std::size_t> next{0};
  std::atomic<bool> stop{false};
  std::mutex m;
  auto work = [&] {
    while (!stop) {
      const std::size_t i = next++;
      if (i >= jobs.size()) return;
      BatchResult r;
      try {
        r = one(jobs[i]);
      } catch (const std::exception& e) {
        r.error = e.what();
      }
      r.ran = true;
      if (!r.ok && !keepGoing) stop = true;
      std::lock_guard g(m);
      results[i] = r;
      if (told) told(jobs[i], r);
    }
  };
  const std::size_t n = std::min<std::size_t>(std::size_t(std::clamp(atOnce, 1, 32)), jobs.size());
  std::vector<std::thread> threads;
  for (std::size_t i = 1; i < n; ++i) threads.emplace_back(work);
  work();
  for (auto& t : threads) t.join();
  return results;
}

BatchResult readRun(const std::vector<std::string>& lines, int exitCode) {
  BatchResult r;
  r.ran = true;
  r.ok = exitCode == 0;
  for (auto& l : lines) {
    if (!l.empty() && l.front() == '{') {
      json j = json::parse(l, nullptr, false);
      if (j.is_object()) {
        r.data = std::move(j);
        continue;
      }
    }
    if (l.rfind("wrote ", 0) == 0 || r.ok) continue;
    r.error += (r.error.empty() ? "" : " ") + (l.rfind("error: ", 0) == 0 ? l.substr(7) : l);
  }
  if (!r.ok && r.error.empty()) r.error = exitCode < 0 ? "the program stopped (a crash, or out of memory)" : "it failed with code " + std::to_string(exitCode);
  return r;
}

int batch(const BatchOptions& o, const std::string& program, const std::vector<std::string>& before, std::ostream& out, std::ostream& err) {
  const auto jobs = planBatch(o);
  auto dump = [](const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); };
  if (o.dryRun) {
    for (auto& j : jobs) {
      out << j.in;
      for (auto& f : j.out) out << " -> " << f;
      out << "\n";
    }
    err << jobs.size() << " files; nothing was run\n";
    return 0;
  }
  if (!o.out.empty()) {
    std::error_code ec;
    fs::create_directories(u8(o.out), ec);
    if (ec) throw std::runtime_error("cannot make the folder " + o.out);
  }
  auto one = [&](const BatchJob& j) {
    std::vector<std::string> args = before;
    args.insert(args.end(), {"script", o.script, "-i", j.in, "--json"});
    for (auto& f : j.out) args.insert(args.end(), {"-o", f});
    if (!o.view.empty()) args.insert(args.end(), {"--view", o.view});
    if (!o.words.empty()) args.push_back("--"), args.insert(args.end(), o.words.begin(), o.words.end());
    std::string why;
    auto child = proc::Child::start(program, args, why, true);
    if (!child) throw std::runtime_error("could not start " + program + ": " + why);
    child->closeInput();
    std::vector<std::string> lines;
    for (std::string l; child->receive(l);) lines.push_back(l);
    return readRun(lines, child->wait());
  };
  auto told = [&](const BatchJob& j, const BatchResult& r) {
    if (o.json) return;
    out << (r.ok ? "ok      " : "failed  ") << j.in;
    if (r.ok && r.data.is_object() && r.data.contains("result")) out << "  " << (r.data["result"].is_string() ? r.data["result"].get<std::string>() : dump(r.data["result"]));
    if (!r.ok) out << "  " << r.error;
    out << std::endl;
  };
  const auto results = runBatch(jobs, o.jobs, o.keepGoing, one, told);
  std::size_t ok = 0, failed = 0, left = 0;
  json all = json::array();
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    const auto& r = results[i];
    r.ok ? ++ok : r.ran ? ++failed : ++left;
    json e{{"file", jobs[i].in}, {"state", r.ok ? "ok" : r.ran ? "failed" : "not run"}};
    if (r.ok && !jobs[i].out.empty()) e["wrote"] = jobs[i].out;
    if (!r.data.is_null()) e["answer"] = r.data;
    if (!r.error.empty()) e["error"] = r.error;
    all.push_back(std::move(e));
  }
  if (o.json) out << dump(all) << "\n";
  err << ok << " done, " << failed << " failed" << (left ? ", " + std::to_string(left) + " not run" : "") << "\n";
  return failed || left ? 1 : 0;
}

}  // namespace ak::ai
