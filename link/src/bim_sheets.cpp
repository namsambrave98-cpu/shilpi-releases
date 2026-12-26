#include <akriti/link/bim_sheets.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace ak::link {
namespace {

using json = nlohmann::json;

std::string text(const json& j, const char* key) { return j.is_object() && j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string(); }

// "A-2" before "A-10".
bool naturally(const std::string& a, const std::string& b) {
  std::size_t i = 0, j = 0;
  auto digit = [](char c) { return std::isdigit((unsigned char)c) != 0; };
  while (i < a.size() && j < b.size()) {
    if (digit(a[i]) && digit(b[j])) {
      std::size_t x = i, y = j;
      while (x < a.size() && digit(a[x])) ++x;
      while (y < b.size() && digit(b[y])) ++y;
      while (i + 1 < x && a[i] == '0') ++i;
      while (j + 1 < y && b[j] == '0') ++j;
      if (x - i != y - j) return x - i < y - j;
      if (const int c = a.compare(i, x - i, b, j, y - j)) return c < 0;
      i = x, j = y;
    } else {
      if (a[i] != b[j]) return a[i] < b[j];
      ++i, ++j;
    }
  }
  return a.size() - i < b.size() - j;
}

}  // namespace

std::vector<BimSheet> bimSheets(LapinEngine& engine) {
  const json nodes = json::parse(engine.nodes(), nullptr, false);
  std::vector<BimSheet> out;
  if (!nodes.is_array()) return out;
  for (const json& n : nodes) {
    if (text(n, "type") != "LapinSheet" || text(n, "id").empty()) continue;
    BimSheet s{text(n, "id"), {}, text(n, "name"), {}};
    if (n.contains("props") && n["props"].is_object()) {
      const json& p = n["props"];
      s.number = text(p, "number");
      s.paper = text(p, "paper");
      if (!s.paper.empty() && s.paper != "custom" && !text(p, "orientation").empty()) s.paper += " " + text(p, "orientation");
    }
    out.push_back(std::move(s));
  }
  std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return naturally(a.number, b.number); });
  return out;
}

std::string bimSheetPdf(LapinEngine& engine, const std::string& id, const std::string& folder, BimColour colour) {
  namespace fs = std::filesystem;
  const fs::path file = fs::path(std::u8string(folder.begin(), folder.end())) / "sheet.pdf";
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  fs::remove(file, ec);
  const auto u8 = file.u8string();
  json params = {{"sheets", json::array({id})}, {"path", std::string(u8.begin(), u8.end())}};
  if (colour != BimColour::AsSheet) params["colorMode"] = colour == BimColour::Greys ? "greyscale" : "blackLines";
  engine.call("export.pdf", params.dump());
  std::ifstream in(file, std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();
  fs::remove(file, ec);
  if (bytes.empty()) throw std::runtime_error("Lapin wrote no PDF for that sheet");
  return bytes;
}

}  // namespace ak::link
