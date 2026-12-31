#include <akriti/steel/joint_settings.hpp>

#include <akriti/geometry.hpp>
#include <akriti/steel/steel.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>

namespace ak::steel {

namespace {
namespace fs = std::filesystem;

fs::path utf8(const std::string& p) { return fs::path(std::u8string(p.begin(), p.end())); }
std::string text(const fs::path& p) {
  const std::u8string u = p.u8string();
  return {u.begin(), u.end()};
}
fs::path folderOf(const std::string& folder, int number) { return utf8(folder) / "steel" / std::to_string(number); }

bool goodName(const std::string& name) {
  if (name.empty() || name.size() > 60 || name == "standard" || name.front() == '.') return false;
  return name.find_first_of("/\\:*?\"<>|\n\r\t") == std::string::npos;
}
}  // namespace

std::vector<std::string> savedSettings(const std::string& folder, const Document& doc, int number) {
  std::set<std::string> names;
  std::error_code error;
  if (!folder.empty())   // none: only what the model keeps
    for (const auto& f : fs::directory_iterator(folderOf(folder, number), error))
      if (f.path().extension() == ".json") names.insert(text(f.path().stem()));
  const std::string head = std::to_string(number) + "/";
  for (const auto& [key, values] : project(doc).jointSettings)
    if (key.rfind(head, 0) == 0) names.insert(key.substr(head.size()));
  names.erase("standard");
  std::vector<std::string> out{"standard"};
  out.insert(out.end(), names.begin(), names.end());
  return out;
}

JointValues loadSettings(const std::string& folder, const Document& doc, int number, const std::string& name) {
  if (name == "standard") return {};
  if (!goodName(name)) throw GeometryError("That is not a name for saved settings.");
  // The person's own file first, so that what they changed since is what they get.
  std::ifstream in;
  if (!folder.empty()) in.open(folderOf(folder, number) / utf8(name + ".json"), std::ios::binary);
  if (in.is_open()) {
    const auto j = nlohmann::json::parse(in, nullptr, false);
    if (!j.is_object()) throw GeometryError("The saved settings '" + name + "' cannot be read.");
    JointValues out;
    for (const auto& [key, value] : j.items())
      if (value.is_string()) out[key] = value.get<std::string>();
    return out;
  }
  const Project pr = project(doc);
  const auto it = pr.jointSettings.find(std::to_string(number) + "/" + name);
  if (it == pr.jointSettings.end()) throw GeometryError("There are no saved settings called '" + name + "'.");
  return it->second;
}

void saveSettings(const std::string& folder, int number, const std::string& name, const JointValues& values) {
  if (name == "standard") throw GeometryError("'standard' is the component's own defaults: save under another name.");
  if (!goodName(name)) throw GeometryError("Use a name without / \\ : * ? \" < > |.");
  const fs::path dir = folderOf(folder, number);
  std::error_code error;
  fs::create_directories(dir, error);
  std::ofstream out(dir / utf8(name + ".json"), std::ios::binary | std::ios::trunc);
  out << nlohmann::json(values).dump(1) << '\n';
  if (!out) throw GeometryError("The settings could not be written.");
}

void rememberSettings(Document& doc, int number, const std::string& name, const JointValues& values) {
  if (name.empty() || name == "standard") return;
  Project pr = project(doc);
  pr.jointSettings[std::to_string(number) + "/" + name] = values;
  Transaction tx(doc, "Joint settings");
  setProject(doc, pr);
}

int applyToJoints(Document& doc, const std::vector<ObjectId>& ids, int number, const JointValues& values,
                  const std::vector<std::string>& keys) {
  Transaction tx(doc, "Joint settings");
  int changed = 0;
  for (ObjectId id : ids) {
    const Entity* e = entityOf(doc, id);
    const JointData* j = e ? e->as<JointData>() : nullptr;
    if (!j || j->number != number) continue;
    Entity n = *e;
    JointValues& now = n.as<JointData>()->values;
    for (const std::string& key : keys) {
      const auto it = values.find(key);
      if (it == values.end() || it->second.empty()) now.erase(key);
      else now[key] = it->second;
    }
    if (n == *e) continue;
    update(doc, id, n);
    ++changed;
  }
  return changed;
}

}  // namespace ak::steel
