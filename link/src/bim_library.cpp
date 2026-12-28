#include <akriti/link/bim_library.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

namespace ak::link {
namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;

std::string readBytes(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string text(const json& o, const char* key) {
  if (!o.is_object()) return {};
  const auto at = o.find(key);
  return at != o.end() && at->is_string() ? at->get<std::string>() : std::string();
}

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

json execute(LapinEngine& lapin, const std::string& command, json args) {
  return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()));
}

std::vector<fs::path> packsIn(const std::string& folder) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (fs::directory_iterator it(fs::u8path(folder), ec), end; !ec && it != end; it.increment(ec)) {
    const auto ext = it->path().extension();
    if (ext == ".lapintypes" || ext == ".lapinprofiles") out.push_back(it->path());
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace

LibraryLoaded loadLibrary(LapinEngine& lapin, const std::string& folder) {
  LibraryLoaded done;
  try {
    lapin.call("shilpi.library", json{{"folder", folder}}.dump());
  } catch (const std::runtime_error&) {  // an add-on without the furniture list
  }
  if (folder.empty()) return done;

  std::set<std::pair<std::string, std::string>> have;  // class and name, as the project has them
  for (auto& n : json::parse(lapin.nodes())) have.emplace(text(n, "type"), lower(text(n, "name")));

  bool open = false;
  const auto begin = [&] {
    if (!open) lapin.call("doc.begin", json{{"label", "BIM library"}}.dump());
    open = true;
  };
  try {
    for (const fs::path& file : packsIn(folder)) {
      const auto u8 = file.filename().u8string();
      const std::string name(u8.begin(), u8.end());
      const std::string bytes = readBytes(file);
      const json pack = json::parse(bytes, nullptr, false);
      try {
        if (text(pack, "format") == "lapin-type-pack" && pack.contains("types") && pack["types"].is_array()) {
          json refs = json::array();
          for (auto& t : pack["types"])
            if (!have.count({text(t, "class"), lower(text(t, "name"))})) refs.push_back(text(t, "ref"));
          if (refs.empty()) continue;
          begin();
          const std::size_t asked = refs.size();
          execute(lapin, "types.importFrom", {{"text", bytes}, {"refs", std::move(refs)}});
          done.types += int(asked);
        } else if (text(pack, "format") == "lapin-profiles" && pack.contains("profiles") && pack["profiles"].is_array()) {
          for (auto& p : pack["profiles"]) {
            if (have.count({"LapinSectionProfile", lower(text(p, "name"))})) continue;
            begin();
            execute(lapin, "profiles.use", {{"profile", p}, {"library", text(pack, "name")}, {"standard", text(pack, "standard")}});
            ++done.profiles;
          }
        } else {
          done.failed.push_back(name + ": it cannot be read");
        }
      } catch (const std::runtime_error& e) {
        done.failed.push_back(name + ": " + e.what());
      }
    }
    if (open) lapin.call("doc.commit", "{}");
  } catch (...) {
    if (open) {
      try {
        lapin.call("doc.rollback", "{}");
      } catch (const std::exception&) {
      }
    }
    throw;
  }
  return done;
}

}  // namespace ak::link
