// Reading .ctb files: a short header, then zlib-packed text of the form
//   key=value   and   key{ ... }
// with strings written after a single quote mark at their start. Widths are numbers of rows in
// custom_lineweight_table, counted from 1; 0 means the object's own width. (This was checked
// against widths measured in drawings plotted with a real office table.)
#include <akriti/draft/db.hpp>
#include <akriti/plotstyles.hpp>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include <stb_image.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace ak::plotstyles {

namespace {

std::string unpack(const std::string& bytes) {
  const auto at = bytes.find("pmzlibcodec");
  if (bytes.rfind("PIAFILEVERSION", 0) != 0 || at == std::string::npos || bytes.size() < at + 11 + 12)
    throw std::runtime_error("this is not a plot style table (.ctb)");
  if (bytes.substr(0, at).find("CTBVER") == std::string::npos)
    throw std::runtime_error("only colour tables (.ctb) are read, not named plot styles (.stb)");
  const char* z = bytes.data() + at + 11 + 12;
  // Real tables unpack to some tens of kB; a file that claims far more is not one.
  std::string s(4u << 20, '\0');
  const int len = stbi_zlib_decode_buffer(s.data(), int(s.size()), z, int(std::min<std::size_t>(bytes.size() - (at + 11 + 12), 4u << 20)));
  if (len < 0) throw std::runtime_error("the plot style table is damaged");
  s.resize(std::size_t(len));
  return s;
}

std::string trim(const std::string& s) {
  const auto a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n\0");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// Flat view of the nested text: "plot_style/0/color" -> "-1".
std::map<std::string, std::string> flatten(const std::string& text) {
  std::map<std::string, std::string> out;
  std::vector<std::string> path;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) {
    line = trim(line);
    if (line.empty()) continue;
    if (line == "}") {
      if (!path.empty()) path.pop_back();
      continue;
    }
    const auto eq = line.find('=');
    if (eq == std::string::npos) {
      if (line.back() == '{') {
        if (path.size() >= 8) throw std::runtime_error("the plot style table is damaged");
        path.push_back(line.substr(0, line.size() - 1));
      }
      continue;
    }
    std::string key, value = line.substr(eq + 1);
    for (auto& p : path) key += p + "/";
    key += line.substr(0, eq);
    if (!value.empty() && value.front() == '"') value.erase(0, 1);
    out[key] = value;
  }
  return out;
}

Table plain(const std::string& name, bool gray) {
  Table t;
  t.name = name;
  for (auto& s : t.styles) {
    if (gray) s.grayscale = true;
    else s.color = 0;
  }
  return t;
}

}  // namespace

Table parse(const std::string& bytes, const std::string& name) {
  auto kv = flatten(unpack(bytes));
  Table t;
  t.name = name, t.description = kv["description"];
  std::vector<double> widths;
  for (int i = 0; i < 1000; ++i) {
    auto it = kv.find("custom_lineweight_table/" + std::to_string(i));
    if (it == kv.end()) break;
    widths.push_back(std::atof(it->second.c_str()));
  }
  bool any = false;
  for (int i = 0; i < 255; ++i) {
    const std::string p = "plot_style/" + std::to_string(i) + "/";
    auto get = [&](const char* k) -> std::optional<long long> {
      auto it = kv.find(p + k);
      if (it == kv.end()) return std::nullopt;
      return std::atoll(it->second.c_str());
    };
    Style& s = t.styles[std::size_t(i) + 1];
    if (auto c = get("color")) {
      any = true;
      const auto own = [](long long v) { return v == -1 || std::uint32_t(v) == 0xC3FFFFFFu; };
      if (!own(*c)) {
        const auto v = get("mode_color").value_or(*c);
        if (!own(v)) s.color = std::uint32_t(v) & 0xFFFFFF;
      }
    }
    if (auto v = get("screen")) s.screen = int(std::clamp<long long>(*v, 0, 100));
    if (auto v = get("color_policy")) s.grayscale = (*v & 2) != 0;
    if (auto v = get("lineweight"); v && *v > 0 && std::size_t(*v) <= widths.size()) {
      const double w = widths[std::size_t(*v) - 1];
      if (w >= 0 && w <= 25) s.width = std::max(w, 0.001);     // 0 in a table is the thinnest line there is
    }
  }
  if (!any) throw std::runtime_error("the plot style table has no colours in it");
  return t;
}

std::shared_ptr<const Table> find(const std::string& nameOrPath) {
  if (nameOrPath.empty() || draft::sameName(nameOrPath, "none")) return nullptr;
  static const auto mono = std::make_shared<const Table>(plain("monochrome", false));
  static const auto gray = std::make_shared<const Table>(plain("grayscale", true));
  if (draft::sameName(nameOrPath, "monochrome")) return mono;
  if (draft::sameName(nameOrPath, "grayscale")) return gray;
  static std::mutex lock;
  static std::map<std::string, std::pair<std::filesystem::file_time_type, std::shared_ptr<const Table>>> kept;
  const std::filesystem::path path(std::u8string(nameOrPath.begin(), nameOrPath.end()));
  std::error_code ec;
  const auto when = std::filesystem::last_write_time(path, ec);
  if (ec) throw std::runtime_error("the plot style table " + nameOrPath + " is not there");
  std::scoped_lock guard(lock);
  auto& k = kept[nameOrPath];
  if (!k.second || k.first != when) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    const auto u = path.stem().u8string();
    k = {when, std::make_shared<const Table>(parse(s.str(), std::string(u.begin(), u.end())))};
  }
  return k.second;
}

int indexOf(std::uint32_t rgb) {
  rgb &= 0xFFFFFF;
  if (rgb == 0 || rgb == 0xFFFFFF) return 7;
  for (int i = 1; i <= 255; ++i)
    if (draft::indexColor(i) == rgb) return i;
  return 0;
}

std::uint32_t printed(const Style& s, std::uint32_t rgb) {
  std::uint32_t c = s.color.value_or(rgb);
  int r = int(c >> 16 & 255), g = int(c >> 8 & 255), b = int(c & 255);
  if (s.grayscale) r = g = b = int(0.299 * r + 0.587 * g + 0.114 * b + 0.5);
  auto screen = [&](int v) { return 255 - ((255 - v) * s.screen + 50) / 100; };
  r = screen(r), g = screen(g), b = screen(b);
  return std::uint32_t(r) << 16 | std::uint32_t(g) << 8 | std::uint32_t(b);
}

Color printed(const Style& s, const Color& c) {
  const auto v = printed(s, std::uint32_t(c.r) << 16 | std::uint32_t(c.g) << 8 | std::uint32_t(c.b));
  Color out = c;
  out.r = std::uint8_t(v >> 16), out.g = std::uint8_t(v >> 8), out.b = std::uint8_t(v);
  return out;
}

}  // namespace ak::plotstyles
