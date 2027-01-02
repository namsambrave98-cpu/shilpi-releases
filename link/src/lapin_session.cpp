// The calls Design Studio makes to Lapin's engine, and keeping the BIM model in step with it.
#include <akriti/link/lapin.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace ak::link {
namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;

std::string readBytes(const std::string& file) {
  std::ifstream in(fs::u8path(file), std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
}  // namespace

struct LapinEngine::Impl {
  std::unique_ptr<LapinSocket> socket;
  int last = 0;
  std::vector<json> pushed;  // nodes sent ahead of a large answer

  json call(const std::string& method, const json& params, int timeoutMs = 180000) {
    const int id = ++last;
    if (!socket->send(json{{"id", id}, {"method", method}, {"params", params}}.dump())) throw std::runtime_error("Lapin closed the connection");
    std::string message;
    while (socket->receive(message, timeoutMs)) {
      json m = json::parse(lapinMessage(message), nullptr, false);
      if (!m.is_object()) continue;
      if (m.contains("event")) {
        // Kept for doc.nodes only; other events (changes made in the Lapin window) are let go.
        if (method == "doc.nodes" && m["event"] == "diff" && m.contains("data") && m["data"].contains("nodes"))
          for (auto& n : m["data"]["nodes"]) pushed.push_back(n);
        continue;
      }
      if (!m.contains("id") || m["id"] != id) continue;
      if (m.contains("error") && m["error"].is_string()) throw std::runtime_error("Lapin: " + m["error"].get<std::string>());
      return m.contains("result") && !m["result"].is_null() ? m["result"] : json::object();
    }
    throw std::runtime_error("Lapin did not answer");
  }
  // Reads past the notices of changes already waiting (another connection's edits), so that doc.nodes
  // does not list what they carry a second time.
  void drain() { call("doc.history", {{"max", 0}}); }
};

LapinEngine::LapinEngine(std::unique_ptr<Impl> impl) : d_(std::move(impl)) {}
LapinEngine::~LapinEngine() = default;

std::unique_ptr<LapinEngine> LapinEngine::connect(int port, int timeoutMs) {
  auto d = std::make_unique<Impl>();
  d->socket = LapinSocket::open(port, timeoutMs);
  if (!d->socket) return nullptr;
  try {
    if (d->call("engine.hello", json::object(), 3000).value("engine", "") != "lapin") return nullptr;
  } catch (const std::exception&) {
    return nullptr;
  }
  return std::unique_ptr<LapinEngine>(new LapinEngine(std::move(d)));
}

std::string LapinEngine::call(const std::string& method, const std::string& params) { return d_->call(method, json::parse(params)).dump(); }

std::string LapinEngine::nodes() {
  d_->drain();
  d_->pushed.clear();
  const json answer = d_->call("doc.nodes", json::object());
  json nodes = json::array();
  for (auto& n : d_->pushed) nodes.push_back(std::move(n));
  d_->pushed.clear();
  if (answer.contains("nodes"))
    for (auto& n : answer["nodes"]) nodes.push_back(n);
  return nodes.dump();
}

LapinEngine::State LapinEngine::state() {
  d_->drain();
  d_->pushed.clear();
  const json answer = d_->call("doc.nodes", json::object());
  State s;
  if (answer.contains("state") && answer["state"].is_object()) {
    const json& st = answer["state"];
    if (st.contains("dirty") && st["dirty"].is_boolean()) s.dirty = st["dirty"];
    if (st.contains("path") && st["path"].is_string()) s.path = st["path"];
  }
  std::vector<json> nodes = std::move(d_->pushed);
  if (answer.contains("nodes"))
    for (auto& n : answer["nodes"]) nodes.push_back(n);
  for (auto& n : nodes) {
    if (!n.is_object()) continue;
    if (n.contains("storeyId") && n["storeyId"].is_string() && !n["storeyId"].get<std::string>().empty()) ++s.elements;
    if (n.value("type", json()) == "IfcBuildingStorey") {
      double z = 0;
      if (n.contains("props") && n["props"].contains("elevation") && n["props"]["elevation"].is_number()) z = n["props"]["elevation"];
      s.storeys.emplace_back(n.contains("name") && n["name"].is_string() ? n["name"].get<std::string>() : std::string(), z);
    }
  }
  return s;
}

void LapinEngine::fresh() { d_->call("project.new", json::object()); }
void LapinEngine::open(const std::string& file) { d_->call("project.open", {{"path", file}}); }
void LapinEngine::save(const std::string& file) { d_->call("project.save", {{"path", file}}); }
int LapinEngine::exportStep(const std::string& file) { return d_->call("project.exportStep", {{"path", file}}).value("solids", 0); }

std::string LapinEngine::importIfc(const std::string& bytes, std::vector<std::string>& notes) {
  const json r = d_->call("project.importIfc", {{"data", base64(bytes.data(), bytes.size())}, {"name", "Design Studio.ifc"}, {"mode", "auto"}, {"group", false}});
  if (r.contains("notes") && r["notes"].is_array())
    for (auto& n : r["notes"])
      if (n.is_string() && notes.size() < 3) notes.push_back(n.get<std::string>());
  const int plain = r.value("references", 0);
  return plain > 0 ? ". As plain shapes Lapin cannot edit: " + std::to_string(plain) : std::string();
}

BimSync::BimSync(std::unique_ptr<LapinEngine> engine, std::string workFile) : engine_(std::move(engine)), file_(std::move(workFile)) {}

void BimSync::load(const std::string* model) {
  std::error_code ec;
  fs::create_directories(fs::u8path(file_).parent_path(), ec);
  fs::remove(fs::u8path(file_), ec);
  if (!model) {
    last_.clear();
    engine_->fresh();
    // Kept in the work file from the start, so that Ctrl+S in Lapin saves there instead of asking where to.
    return engine_->save(file_);
  }
  {
    std::ofstream out(fs::u8path(file_), std::ios::binary | std::ios::trunc);
    out.write(model->data(), std::streamsize(model->size()));
    if (!out) throw std::runtime_error("the BIM model could not be written for Lapin to open");
  }
  engine_->open(file_);
  last_ = *model;
}

std::optional<std::string> BimSync::pull() {
  const LapinEngine::State s = engine_->state();
  std::error_code ec;
  // A new project that nothing stands in is not a BIM model yet.
  const bool something = !last_.empty() || s.elements > 0;
  const bool ours = !s.path.empty() && fs::equivalent(fs::u8path(s.path), fs::u8path(file_), ec) && !ec;
  if (!something) return std::nullopt;
  if (s.dirty || !ours) engine_->save(file_);
  if (!fs::exists(fs::u8path(file_), ec)) return std::nullopt;
  std::string now = readBytes(file_);
  if (now.empty() || now == last_) return std::nullopt;
  last_ = now;
  return now;
}

namespace {
std::vector<BimStep>& openSteps() {
  static std::vector<BimStep> steps;
  return steps;
}
std::vector<BimStep>& leaveSteps() {
  static std::vector<BimStep> steps;
  return steps;
}
std::vector<BimStep>& lastSteps() {
  static std::vector<BimStep> steps;
  return steps;
}
}  // namespace

void onBimOpen(BimStep step) { openSteps().push_back(std::move(step)); }
void onBimLeave(BimStep step) { leaveSteps().push_back(std::move(step)); }
void onBimLeaveLast(BimStep step) { lastSteps().push_back(std::move(step)); }
void runBimOpen(LapinEngine& engine, Document& doc) {
  for (auto& s : openSteps()) s(engine, doc);
}
void runBimLeave(LapinEngine& engine, Document& doc) {
  for (auto& s : leaveSteps()) s(engine, doc);
  for (auto& s : lastSteps()) s(engine, doc);
}

}  // namespace ak::link
