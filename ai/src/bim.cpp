#include <akriti/ai/bim.hpp>

#include <akriti/ai/child.hpp>
#include <akriti/ai/toolbox.hpp>
#include <akriti/bim.hpp>
#include <akriti/bim_view.hpp>
#include <akriti/draft/files.hpp>
#include <akriti/link/bim_drawings.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace ak::ai {

namespace fs = std::filesystem;

namespace {

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) {
  const auto s = p.u8string();
  return {s.begin(), s.end()};
}
std::string low(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
fs::path environment(const char* name) {
#if defined(_WIN32)
  const std::wstring wide(name, name + std::char_traits<char>::length(name));
  const wchar_t* v = _wgetenv(wide.c_str());
#else
  const char* v = std::getenv(name);
#endif
  return v ? fs::path(v) : fs::path();
}
#if defined(_WIN32)
constexpr const char* kHost = "lapin-host.exe";
#else
constexpr const char* kHost = "lapin-host";
#endif

const std::initializer_list<const char*> kHostCommands = {"scripting.", "graphs.", "marks.renumber", "markRules.renumber", "speckle.",
                                                          "archicad.", "material.renumberKeys", "references.delete", "render.", "sheets.renumber"};
const std::initializer_list<const char*> kHostQueries = {"graphs.", "speckle.", "archicad.", "references.scan", "render."};

bool startsWith(const std::string& s, std::initializer_list<const char*> l) {
  return std::any_of(l.begin(), l.end(), [&](const char* p) { return s.rfind(p, 0) == 0; });
}

// A file or folder named by its path, anywhere in the call.
bool namesFile(const json& j, bool underPathKey, int depth) {
  if (depth > 64) return true;
  if (j.is_object()) {
    for (auto& [k, v] : j.items()) {
      const std::string key = low(k);
      const bool path = key == "path" || key == "paths" || key == "folder" || key == "directory" || key == "dir";
      if (namesFile(v, path, depth + 1)) return true;
    }
    return false;
  }
  if (j.is_array()) return std::any_of(j.begin(), j.end(), [&](const json& v) { return namesFile(v, underPathKey, depth + 1); });
  return underPathKey && j.is_string() && j.get<std::string>().find_first_not_of(" \t\r\n") != std::string::npos;
}

bool hostCommand(const json& p, int depth) {
  const std::string command = p.is_object() && p.contains("command") && p["command"].is_string() ? p["command"].get<std::string>() : std::string();
  if (startsWith(command, kHostCommands)) return true;
  if (depth > 8 || !p.is_object() || !p.contains("args") || !p["args"].is_object()) return false;
  const json& a = p["args"];
  if (command == "edit.batch" && a.contains("steps") && a["steps"].is_array())
    for (auto& s : a["steps"])
      if (hostCommand(s, depth + 1)) return true;
  return command == "array.editSource" && hostCommand(a, depth + 1);
}

json nodesOf(link::LapinEngine& engine) { return json::parse(engine.nodes(), nullptr, false); }
std::string text(const json& n, const char* key) { return n.contains(key) && n[key].is_string() ? n[key].get<std::string>() : std::string(); }
double elevationOf(const json& n) {
  return n.contains("props") && n["props"].is_object() && n["props"].contains("elevation") && n["props"]["elevation"].is_number()
             ? n["props"]["elevation"].get<double>()
             : 0;
}

struct Entry {
  std::string name, label, about;
  std::vector<std::string> args;
  bool query = false;
};

std::vector<Entry> catalogue(link::LapinEngine& engine) {
  std::map<std::string, std::string> labels;
  const json info = bimCall(engine, "session.info");
  if (info.contains("commands"))
    for (auto& c : info["commands"]) labels[text(c, "name")] = text(c, "label");
  const json cat = bimCall(engine, "session.catalogue");
  std::vector<Entry> out;
  for (const bool query : {false, true}) {
    const char* key = query ? "queries" : "commands";
    if (!cat.contains(key)) continue;
    for (auto& c : cat[key]) {
      Entry e{text(c, "name"), "", text(c, "description"), {}, query};
      e.label = labels.count(e.name) ? labels[e.name] : text(c, "label");
      if (c.contains("args"))
        for (auto& a : c["args"]) e.args.push_back(text(a, "name"));
      out.push_back(std::move(e));
    }
  }
  return out;
}

std::string line(const Entry& e) {
  std::string args;
  for (auto& a : e.args) args += (args.empty() ? "" : ", ") + a;
  std::string s = e.query ? "bim.query('" + e.name + "'" + (args.empty() ? "" : ", {" + args + "}") + ")"
                          : "bim." + e.name + "(" + (args.empty() ? "" : "{" + args + "}") + ")";
  const std::string& said = e.about.empty() ? e.label : e.about;
  return said.empty() ? s : s + "  // " + said;
}

}  // namespace

std::string bimEngineFolder() {
  std::vector<fs::path> roots;
  if (const fs::path named = environment("SHILPI_BIM"); !named.empty()) roots.push_back(named);
#if defined(_WIN32)
  const fs::path own = u8(proc::ownProgram()).parent_path();
  const fs::path local = environment("LOCALAPPDATA");
  roots.push_back(own.parent_path() / "bim" / "Lapin");
  roots.push_back(own / "bim" / "Lapin");
  if (!local.empty()) roots.push_back(local / "Akriti" / "bim" / "Lapin"), roots.push_back(local / "Lapin");
#endif
  std::error_code ec;
  for (auto& r : roots)
    if (fs::exists(r / kHost, ec) && fs::exists(r / "resources" / "product.json", ec)) return str(r);
  return {};
}

// The process and what it says after it is ready, read and dropped so that it never waits on a full pipe.
struct BimEngine::Running {
  std::unique_ptr<proc::Child> child;
  std::thread drain;
  fs::path work;
  ~Running() {
    // Ended and collected before its output is read to the end: on Linux Lapin leaves a small guard
    // that holds that output open until the engine's process is gone altogether.
    if (child) child->kill(), child->wait();
    if (drain.joinable()) drain.join();
    child.reset();
    std::error_code ec;
    if (!work.empty()) fs::remove_all(work, ec);
  }
};

BimEngine::BimEngine() : run_(std::make_unique<Running>()) {}
BimEngine::~BimEngine() = default;

std::unique_ptr<BimEngine> BimEngine::start() {
  const std::string folder = bimEngineFolder();
  if (folder.empty()) throw std::runtime_error("the BIM add-on is not installed: in " AK_APP_NAME ", open the BIM screen and install it");
  std::unique_ptr<BimEngine> e(new BimEngine);
  std::random_device rd;
  e->run_->work = fs::temp_directory_path() / ("design-studio-bim-" + std::to_string(rd()) + std::to_string(rd()));
  fs::create_directories(e->run_->work / "user");
#if defined(_WIN32)
  const int pid = _getpid();
#else
  const int pid = int(getpid());
#endif
  std::string why;
  e->run_->child = proc::Child::start(str(u8(folder) / kHost),
                                      {"--product", str(u8(folder) / "resources" / "product.json"), "--modules-dir", str(u8(folder) / "resources" / "modules"),
                                       "--user-dir", str(e->run_->work / "user"), "--port", "auto", "--parent-pid", std::to_string(pid)},
                                      why);
  if (!e->run_->child) throw std::runtime_error("the BIM engine did not start: " + why);
  // It is given a minute to say it is ready.
  std::mutex m;
  std::condition_variable done;
  bool ready = false;
  std::thread watch([&] {
    std::unique_lock lock(m);
    if (!done.wait_for(lock, std::chrono::seconds(60), [&] { return ready; })) e->run_->child->kill(), e->run_->child->wait();
  });
  std::string said;
  while (e->run_->child->receive(said)) {
    if (said.rfind("LAPIN_HOST_READY ", 0) != 0) continue;
    const json j = json::parse(said.substr(17), nullptr, false);
    if (j.is_object() && j.contains("port") && j["port"].is_number_integer()) e->port_ = j["port"].get<int>();
    break;
  }
  {
    std::lock_guard lock(m);
    ready = true;
  }
  done.notify_all();
  watch.join();
  if (!e->port_) throw std::runtime_error("the BIM engine stopped before it was ready");
  e->run_->drain = std::thread([child = e->run_->child.get()] {
    for (std::string l; child->receive(l);) {
    }
  });
  auto engine = link::LapinEngine::connect(e->port_, 5000);
  if (!engine) throw std::runtime_error("the BIM engine does not answer");
  e->sync_ = std::make_unique<link::BimSync>(std::move(engine), str(e->run_->work / "model.lapin"));
  return e;
}

std::string bimRefused(const std::string& method, const json& params) {
  if (namesFile(params, false, 0)) return "BIM calls take no file paths; use open(), save() and exportTo()";
  if (method == "doc.execute" && hostCommand(params, 0)) return "That BIM command is for the person only";
  if (method == "doc.query" && params.contains("name") && params["name"].is_string() && startsWith(params["name"].get<std::string>(), kHostQueries))
    return "That BIM query is for the person only";
  return {};
}

json bimCall(link::LapinEngine& engine, const std::string& method, const json& params) {
  return json::parse(engine.call(method, params.dump(-1, ' ', false, json::error_handler_t::replace)));
}

json bimSummary(link::LapinEngine& engine) {
  json storeys = json::array(), types = json::array();
  std::map<std::string, int> elements;
  for (const json& n : nodesOf(engine)) {
    if (!n.is_object()) continue;
    const std::string cls = text(n, "type");
    if (cls == "IfcBuildingStorey") storeys.push_back({{"id", text(n, "id")}, {"name", plainText(text(n, "name"), 60)}, {"elevation", elevationOf(n)}});
    else if (cls.size() > 4 && cls.compare(cls.size() - 4, 4, "Type") == 0) {
      if (types.size() < 40) types.push_back({{"id", text(n, "id")}, {"class", cls}, {"name", plainText(text(n, "name"), 60)}});
    } else if (!text(n, "storeyId").empty()) ++elements[cls];
  }
  return {{"units", "m"}, {"storeys", storeys}, {"elements", elements}, {"types", types}};
}

json bimObjects(link::LapinEngine& engine, const json& filter) {
  if (!filter.is_object()) throw ToolError("bim.objects() takes {class, storey, name}");
  auto want = [&](const char* k) { return low(text(filter, k)); };
  const std::string cls = want("class"), storey = want("storey"), name = want("name");
  const json nodes = nodesOf(engine);
  std::map<std::string, std::string> storeys;
  for (const json& n : nodes)
    if (n.is_object() && text(n, "type") == "IfcBuildingStorey") storeys[text(n, "id")] = low(text(n, "name"));
  json out = json::array();
  for (const json& n : nodes) {
    if (!n.is_object()) continue;
    const std::string on = text(n, "storeyId"), type = text(n, "type");
    if (cls.empty() ? on.empty() : low(type) != cls && low(type) != "ifc" + cls) continue;
    if (!storey.empty() && low(on) != storey && storeys[on] != storey) continue;
    if (!name.empty() && low(text(n, "name")).find(name) == std::string::npos) continue;
    out.push_back({{"id", text(n, "id")}, {"class", type}, {"name", plainText(text(n, "name"), 80)}, {"storey", on},
                   {"props", n.contains("props") ? n["props"] : json::object()}});
    if (out.size() >= 500) break;
  }
  return out;
}

std::string bimFind(link::LapinEngine& engine, const std::string& query, bool all) {
  std::vector<std::string> words;
  std::stringstream ss(low(query));
  for (std::string w; ss >> w;)
    if (w != "bim") words.push_back(w.size() > 3 && w.back() == 's' ? w.substr(0, w.size() - 1) : w);
  std::vector<std::pair<int, std::string>> hits;
  for (const Entry& e : catalogue(engine)) {
    if (!all && startsWith(e.name, e.query ? kHostQueries : kHostCommands)) continue;
    const std::string name = low(e.name), label = low(e.label + " " + e.about);
    int score = 0, found = 0;
    for (auto& w : words) {
      const bool inName = name.find(w) != std::string::npos, inLabel = label.find(w) != std::string::npos;
      score += (inName ? 12 : 0) + (inLabel ? 5 : 0);
      found += inName || inLabel;
    }
    // Every word found counts for more than one found twice; then the shorter name.
    if (score) hits.push_back({found * 1000 + score * 10 - int(std::min<std::size_t>(name.size() / 4, 9)), line(e)});
  }
  std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first > b.first; });
  std::string out;
  for (std::size_t i = 0; i < hits.size() && i < 8; ++i) out += hits[i].second + "\n";
  return out;
}

std::vector<std::uint8_t> bimPicture(link::LapinEngine& engine, const std::string& wanted, const PictureRequest& q) {
  const std::string want = low(plainText(wanted, 120));
  std::string id, all;
  double lowest = 1e300;
  for (const json& n : nodesOf(engine)) {
    if (!n.is_object()) continue;
    const bool floor = text(n, "type") == "IfcBuildingStorey";
    if (!floor && text(n, "type") != "LapinView") continue;
    if (!floor && n.contains("props") && n["props"].is_object() && text(n["props"], "kind") == "3d") continue;
    const std::string name = plainText(text(n, "name"), 60), key = floor ? "plan:" + text(n, "id") : text(n, "id");
    all += (all.empty() ? "" : ", ") + name;
    if (want.empty() ? floor && elevationOf(n) < lowest : low(name) == want || text(n, "id") == wanted) id = key, lowest = elevationOf(n);
  }
  if (id.empty()) throw ToolError(all.empty() ? std::string("There is no BIM model here") : "The BIM model has no view called " + plainText(wanted, 60) + ". Views: " + all);
  std::random_device rd;
  const fs::path file = fs::temp_directory_path() / ("design-studio-view-" + std::to_string(rd()) + std::to_string(rd()) + ".dxf");
  struct Remove {
    const fs::path& p;
    ~Remove() {
      std::error_code ec;
      fs::remove(p, ec);
    }
  } remove{file};
  bimCall(engine, "export.dxf", {{"id", id}, {"path", str(file)}});
  draft::MemDb db;
  std::string notes;
  if (!draft::readDrawingFile(str(file), db, notes)) throw ToolError("The BIM view could not be read: " + notes);
  if (db.order().empty()) throw ToolError("Nothing is on this plan" + (wanted.empty() ? std::string() : " (" + plainText(wanted, 60) + ")") + " yet. bim.objects() tells on which storey things are, and a command's storeyId puts them on another");
  PictureRequest flat = q;
  flat.view = "draft", flat.drawn.clear();
  return drawingPicture(db, flat);
}

std::string bimUsage(link::LapinEngine& engine, const std::string& command) {
  for (const Entry& e : catalogue(engine))
    if (e.name == command) return line(e);
  return {};
}

bool bimTake(link::BimSync& sync, Document& doc) {
  const auto model = sync.pull();
  if (!model) return false;
  doc.setBimModel(*model);
  const auto state = sync.engine().state();
  const std::string step = sync.workFile() + ".step";
  std::error_code ec;
  fs::remove(u8(step), ec);
  std::vector<bim::Storey> storeys;
  for (auto& [name, metres] : state.storeys) storeys.push_back({name, metres * 1000.0});
  const bool solids = state.elements > 0 && sync.engine().exportStep(step) > 0;
  if (solids) try {
      link::offerBimPlans(sync.engine());
    } catch (const std::exception&) {  // without them each floor is cut here
    }
  doc.begin(bim::kShowStep);   // one step, or part of the script's
  try {
    bim::showModel(doc, solids ? step : std::string(), storeys);
  } catch (...) {
    doc.rollback();
    throw;
  }
  doc.commit();
  fs::remove(u8(step), ec);
  return true;
}

bool bimOnly(const Document& doc) {
  if (!doc.bimModel()) return false;
  for (auto& [id, o] : doc.state().objects)
    if (o->bim && !o->userText.count(bim::kViewKey)) return false;
  return true;
}

void bimExportIfc(const Document& doc, const std::string& path) {
  if (!doc.bimModel()) throw ToolError("This file has no BIM model");
  auto engine = BimEngine::start();
  engine->sync().load(doc.bimModel().get());
  bimCall(engine->sync().engine(), "project.exportIfc", {{"path", str(fs::absolute(u8(path)))}});
}

}  // namespace ak::ai
