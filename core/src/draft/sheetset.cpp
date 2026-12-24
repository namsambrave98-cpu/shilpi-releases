#include <akriti/draft/db.hpp>
#include <akriti/draft/sheetset.hpp>

#include <algorithm>
#include <filesystem>
#include <sstream>

namespace ak::draft {

namespace {
namespace fs = std::filesystem;
fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { auto s = p.generic_u8string(); return std::string(s.begin(), s.end()); }
std::string oneLine(std::string s) { for (char& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' '; return s; }
// The same file whichever way its slashes lean.
bool samePath(std::string a, std::string b) {
  std::replace(a.begin(), a.end(), '\\', '/');
  std::replace(b.begin(), b.end(), '\\', '/');
  return sameName(a, b);
}
std::string beside(const std::string& set, const std::string& file) {
  if (file.empty()) return "";
  const fs::path rel = u8(file).lexically_normal().lexically_relative(u8(set).parent_path().lexically_normal());
  return rel.empty() || std::count(rel.begin(), rel.end(), fs::path("..")) > 4 ? file : str(rel);
}
std::string whole(const std::string& set, std::string file) {
  if (file.empty()) return "";
#if !defined(_WIN32)
  std::replace(file.begin(), file.end(), '\\', '/');
#endif
  const fs::path p = u8(file);
  return str((p.is_absolute() ? p : u8(set).parent_path() / p).lexically_normal());
}
std::vector<std::string> cells(const std::string& l) {
  std::vector<std::string> v{""};
  for (char c : l) if (c == '\t') v.emplace_back(); else if (c != '\r') v.back() += c;
  return v;
}
}  // namespace

SheetSet& SheetSet::current() { static SheetSet s; return s; }

std::string SheetSet::write() const {
  std::ostringstream o;
  o << "Akriti sheet set 1\nname\t"   // the file's own mark, kept from before the rename
    << oneLine(name) << "\nabout\t" << oneLine(about) << "\nbase\t" << oneLine(beside(path, base)) << "\n# sheet, number, title, drawing, layout, group, in the PDF\n";
  for (auto& s : sheets) o << "sheet\t" << oneLine(s.number) << "\t" << oneLine(s.title) << "\t" << oneLine(beside(path, s.file)) << "\t" << oneLine(s.layout) << "\t" << oneLine(s.group) << "\t" << (s.plot ? 1 : 0) << "\n";
  return o.str();
}
bool SheetSet::read(const std::string& text, const std::string& at, std::string& why) {
  std::istringstream f(text);
  std::string l;
  if (!std::getline(f, l) || l.rfind("Akriti sheet set", 0) != 0) { why = "It is not a sheet set of " AK_APP_NAME "."; return false; }
  SheetSet s;
  s.path = at;
  while (std::getline(f, l)) {
    if (l.empty() || l[0] == '#') continue;
    auto c = cells(l);
    c.resize(std::max<std::size_t>(c.size(), 7));
    if (c[0] == "name") s.name = c[1];
    else if (c[0] == "about") s.about = c[1];
    else if (c[0] == "base") s.base = whole(at, c[1]);
    else if (c[0] == "sheet" && !c[3].empty()) s.sheets.push_back({c[1], c[2], whole(at, c[3]), c[4], c[5], c[6] != "0"});
  }
  *this = std::move(s);
  return true;
}

const Sheet* SheetSet::find(const std::string& file, const std::string& layout) const {
  for (auto& s : sheets) if (sameName(s.layout, layout) && samePath(s.file, file)) return &s;
  return nullptr;
}
std::optional<std::string> SheetSet::field(const std::string& kind, const std::string& file, const std::string& layout) const {
  if (path.empty()) return {};
  const std::string k = lower(kind);
  // Another job's drawing keeps what it said.
  if (std::none_of(sheets.begin(), sheets.end(), [&](auto& s) { return samePath(s.file, file); })) return {};
  if (k == "setname") return name;
  if (k == "setabout") return about;
  if (k == "setcount") return std::to_string(sheets.size());
  auto* s = find(file, layout);
  if (!s) return {};
  if (k == "setnumber") return s->number;
  if (k == "settitle") return s->title;
  if (k == "setgroup") return s->group;
  return {};
}

std::string SheetSet::nextNumber(const std::string& group) const {
  std::string last;
  for (auto& s : sheets) if (sameName(s.group, group) && !s.number.empty()) last = s.number;
  if (last.empty()) {
    // A group without sheets gets the next number of the whole set, so none comes twice.
    for (auto& s : sheets) if (!s.number.empty()) last = s.number;
    if (last.empty()) return "1";
  }
  for (int guard = 0; guard < 10000; ++guard) {
    std::size_t e = last.size();
    while (e > 0 && !std::isdigit(static_cast<unsigned char>(last[e - 1]))) --e;
    std::size_t b = e;
    while (b > 0 && std::isdigit(static_cast<unsigned char>(last[b - 1]))) --b;
    if (b == e) last += "-2";
    else {
      std::string d = last.substr(b, e - b);
      std::size_t i = d.size();
      while (i > 0 && d[i - 1] == '9') d[--i] = '0';
      if (i) ++d[i - 1]; else d = "1" + d;
      last = last.substr(0, b) + d + last.substr(e);
    }
    if (std::none_of(sheets.begin(), sheets.end(), [&](auto& s) { return sameName(s.number, last); })) return last;
  }
  return last;
}
bool SheetSet::move(std::size_t at, int by) {
  if (at >= sheets.size()) return false;
  for (std::size_t i = at + std::size_t(by); i < sheets.size(); i += std::size_t(by))      // wraps past the start, and ends there
    if (sameName(sheets[i].group, sheets[at].group)) { std::swap(sheets[i], sheets[at]); return true; }
  return false;
}
void SheetSet::put(Sheet s) {
  std::size_t to = sheets.size();
  for (std::size_t i = 0; i < sheets.size(); ++i) if (sameName(sheets[i].group, s.group)) to = i + 1;
  sheets.insert(sheets.begin() + std::ptrdiff_t(to), std::move(s));
}
std::vector<std::string> SheetSet::groups() const {
  std::vector<std::string> g;
  for (auto& s : sheets) if (std::none_of(g.begin(), g.end(), [&](auto& q) { return sameName(q, s.group); })) g.push_back(s.group);
  return g;
}
std::string SheetSet::list(bool files) const {
  std::string o = files ? "No.\tTitle\tDrawing\n" : "No.\tTitle\n";
  for (auto& g : groups()) for (auto& s : sheets) if (sameName(s.group, g)) o += oneLine(s.number) + "\t" + oneLine(s.title) + (files ? "\t" + str(u8(s.file).filename()) : "") + "\n";
  return o;
}

}  // namespace ak::draft
