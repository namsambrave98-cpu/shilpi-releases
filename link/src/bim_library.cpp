#include <akriti/link/bim_library.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace ak::link {
namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;

fs::path inside(const std::string& folder, const std::string& file) { return fs::u8path(folder) / fs::u8path(file); }

std::string readBytes(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

json readJson(const fs::path& file) { return json::parse(readBytes(file), nullptr, false); }

std::string text(const json& o, const char* key) {
  const auto at = o.find(key);
  return o.is_object() && at != o.end() && at->is_string() ? at->get<std::string>() : std::string();
}

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// A file name of the index, which must stay inside the library.
bool safe(const std::string& file) {
  const fs::path p = fs::u8path(file);
  return !file.empty() && p.is_relative() && std::find(p.begin(), p.end(), fs::path("..")) == p.end();
}

std::string sizeOf(const json& model) {
  const auto at = model.find("size");
  if (at == model.end() || !at->is_array() || at->size() != 3) return {};
  for (auto& v : *at)
    if (!v.is_number()) return {};
  char out[64];
  std::snprintf(out, sizeof out, "%.0f x %.0f x %.0f mm", (*at)[0].get<double>() * 1000, (*at)[1].get<double>() * 1000, (*at)[2].get<double>() * 1000);
  return out;
}

void readPack(const fs::path& file, const std::string& name, std::vector<LibraryItem>& out) {
  const json pack = readJson(file);
  if (!pack.is_object()) return;
  const std::string format = text(pack, "format");
  const bool profiles = format == "lapin-profiles";
  if (!profiles && format != "lapin-type-pack") return;
  const auto list = pack.find(profiles ? "profiles" : "types");
  if (list == pack.end() || !list->is_array()) return;
  std::string category = text(pack, "name");
  for (const std::string by : {"Design Studio ", "Shilpi "})  // the second: a library downloaded before the rename
    if (category.rfind(by, 0) == 0) category = category.substr(by.size());
  if (!category.empty()) category[0] = char(std::toupper(static_cast<unsigned char>(category[0])));
  for (auto& t : *list) {
    LibraryItem item;
    item.kind = profiles ? LibraryItem::Kind::Profile : LibraryItem::Kind::Type;
    item.name = text(t, "name");
    item.category = category;
    item.file = name;
    item.key = profiles ? item.name : text(t, "ref");
    if (!item.name.empty() && !item.key.empty()) out.push_back(std::move(item));
  }
}

void readModels(const std::string& folder, std::vector<LibraryItem>& out) {
  const json index = readJson(inside(folder, "models/index.json"));
  if (!index.is_object() || !index.contains("models") || !index["models"].is_array()) return;
  for (auto& m : index["models"]) {
    LibraryItem item;
    item.kind = LibraryItem::Kind::Model;
    item.name = text(m, "name");
    item.category = "Furniture: " + text(m, "category");
    item.detail = sizeOf(m);
    item.file = text(m, "file");
    item.key = item.name;
    if (!item.name.empty() && safe(item.file)) out.push_back(std::move(item));
  }
}

json execute(LapinEngine& lapin, const std::string& command, json args) {
  return json::parse(lapin.call("doc.execute", json{{"command", command}, {"args", std::move(args)}}.dump()));
}

// The furniture type that places a model: the one already there, else the model imported and a type made
// of it, as Lapin's own gallery does (an imported model alone cannot be placed).
std::string modelType(LapinEngine& lapin, const std::string& folder, const LibraryItem& item) {
  // Read from the model's nodes: types.list leaves imported types, as these are, out.
  for (auto& n : json::parse(lapin.nodes())) {
    if (text(n, "type") != "IfcFurnitureType" || text(n, "name") != item.name) continue;
    if (n.contains("props") && n["props"].contains("spec") && text(n["props"]["spec"], "kind") == "model") return text(n, "id");
  }
  const json index = readJson(inside(folder, "models/index.json"));
  if (index.is_object() && index.contains("models"))
    for (auto& m : index["models"]) {
      if (text(m, "file") != item.file || !safe(item.file)) continue;
      const std::string data = readBytes(inside(folder, item.file));
      if (data.empty()) throw std::runtime_error("the library's file for it is missing");
      json args{{"data", base64(data.data(), data.size())}, {"name", item.name}, {"licence", text(m, "licence")},
                {"source", text(m, "author") + ", " + text(m, "source")}, {"group", text(m, "category")}};
      for (const char* key : {"predefined", "size", "slots", "mount"})
        if (m.contains(key)) args[key] = m[key];
      const std::string model = text(execute(lapin, "furniture.importModel", std::move(args)), "model");
      if (model.empty()) return {};
      return text(execute(lapin, "furniture.createType", {{"kind", "model"}, {"name", item.name}, {"spec", {{"model", model}}}}), "id");
    }
  throw std::runtime_error("the library no longer lists it");
}

}  // namespace

std::vector<LibraryItem> libraryItems(const std::string& folder) {
  std::vector<LibraryItem> out;
  std::error_code ec;
  std::vector<std::string> packs;
  for (fs::directory_iterator it(fs::u8path(folder), ec), end; !ec && it != end; it.increment(ec)) {
    const auto ext = it->path().extension();
    if (ext == ".lapintypes" || ext == ".lapinprofiles") {
      const auto name = it->path().filename().u8string();
      packs.emplace_back(name.begin(), name.end());
    }
  }
  std::sort(packs.begin(), packs.end());
  for (auto& name : packs) readPack(inside(folder, name), name, out);
  readModels(folder, out);
  return out;
}

bool libraryMatches(const LibraryItem& item, const std::string& search) {
  const std::string in = lower(item.name + " " + item.category), words = lower(search);
  for (std::size_t from = 0; from < words.size();) {
    const std::size_t to = std::min(words.find(' ', from), words.size());
    if (to > from && in.find(words.substr(from, to - from)) == std::string::npos) return false;
    from = to + 1;
  }
  return true;
}

LibraryAdded addFromLibrary(LapinEngine& lapin, const std::string& folder, const LibraryItem& item) {
  const std::string name = "\"" + item.name + "\"";
  if (item.kind == LibraryItem::Kind::Profile) {  // a section, not a thing to place: column and beam types use it
    const json pack = readJson(inside(folder, item.file));
    if (!pack.is_object() || !pack.contains("profiles") || !pack["profiles"].is_array()) throw std::runtime_error("its pack cannot be read");
    for (auto& p : pack["profiles"]) {
      if (text(p, "name") != item.key) continue;
      // Copied into the project, or the copy already there is kept.
      execute(lapin, "profiles.use", {{"profile", p}, {"library", text(pack, "name")}, {"standard", text(pack, "standard")}});
      return {false, name + " is in the project's profiles, for column, beam and steel types.", {}};
    }
    throw std::runtime_error("the library no longer lists it");
  }
  std::string id;
  if (item.kind == LibraryItem::Kind::Model) {
    id = modelType(lapin, folder, item);
  } else {
    const std::string pack = readBytes(inside(folder, item.file));
    const json made = execute(lapin, "types.importFrom", {{"text", pack}, {"refs", json::array({item.key})}});
    if (made.contains("types"))
      for (auto& t : made["types"])
        if (text(t, "ref") == item.key) id = text(t, "id");
  }
  if (id.empty()) throw std::runtime_error("Lapin did not take it");
  try {
    lapin.call("shilpi.place", json{{"typeId", id}}.dump());
  } catch (const std::runtime_error&) {
    return {false, name + " is in the project. Pick it from BIM's own tools to place it.", id};
  }
  return {true, name + " is in the project. Click in the view to place it.", id};
}

}  // namespace ak::link
