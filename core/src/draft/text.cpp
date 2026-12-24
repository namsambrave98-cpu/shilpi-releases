#include <akriti/draft/text.hpp>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include <stb_truetype.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace ak::draft {

// ---- the stroke font ----------------------------------------------------------------------------------------
// Each letter: x scale, advance, then strokes. A point is a digit (x) and a letter (y): D is the
// baseline, L the top of a capital, I the top of a small letter, A below the line.
// '~' starts a curve through control points, '@' a closed one.
namespace {
struct Glyph { char32_t c; float sx, adv; const char* s; };
const Glyph kGlyphs[] = {
    {' ', 1, 5, ""},
    {'A', 1, 8, "0D3L6D 1G5G"}, {'B', 1, 7.8f, "3H0H 3D0D0L3L ~3L5L5H3H ~3H6H6D3D"}, {'C', 1, 8, "~6J6L3L0L0H0D3D6D6F"},
    {'D', 1, 8, "3D0D0L3L ~3L6L6H6D3D"}, {'E', 1, 7, "5L0L0D5D 0H4H"}, {'F', 1, 6.6f, "5L0L0D 0H4H"},
    {'G', 1, 8, "~6J6L3L0L0H0D3D6D6G 6G4G"}, {'H', 1, 8, "0D0L 6D6L 0H6H"}, {'I', 1, 2, "0D0L"}, {'J', 1, 6, "4L4G ~4G4D2D0D0F"},
    {'K', 1, 7.6f, "0D0L 6L0F 2H6D"}, {'L', 1, 6.4f, "0L0D5D"}, {'M', 1, 8.4f, "0D0L3F6L6D"}, {'N', 1, 8, "0D0L6D6L"},
    {'O', 1, 8, "@3L6L6H6D3D0D0H0L"}, {'P', 1, 7.6f, "0D0L3L 3H0H ~3L6L6H3H"}, {'Q', 1, 8, "@3L6L6H6D3D0D0H0L 4F6C"},
    {'R', 1, 7.8f, "0D0L3L 3H0H ~3L6L6H3H 3H6D"}, {'S', 1, 7.8f, "~6J6L3L0L0H3H6H6D3D0D0F"}, {'T', 1, 7, "0L6L 3L3D"},
    {'U', 1, 8, "0L0G ~0G0D3D6D6G 6G6L"}, {'V', 1, 7.4f, "0L3D6L"}, {'W', 1, 9.6f, "0L2D4L6D8L"}, {'X', 1, 7.4f, "0D6L 0L6D"},
    {'Y', 1, 7, "0L3H6L 3H3D"}, {'Z', 1, 7.6f, "0L6L0D6D"},
    {'0', .83f, 7, "@3L6L6H6D3D0D0H0L"}, {'1', .83f, 7, "1J3L3D"}, {'2', .83f, 7, "~0J0L3L6L6I3F0D 0D6D"}, {'3', .83f, 7, "~0J0L3L6L6H3H ~3H6H6D3D0D0F"},
    {'4', .83f, 7, "4D4L0F6F"}, {'5', .83f, 7, "5L1L0H ~0H3I6I6D3D0D0F"}, {'6', .83f, 7, "~5L1K0H0D3D6D6I3I0I0F"}, {'7', .83f, 7, "0L6L2D"},
    {'8', .83f, 7, "@3L6L6H3H0H0L @3H6H6D3D0D0H"}, {'9', .83f, 7, "~1D5E6H6L3L0L0G3G6G6J"},
    {'a', 1, 6, "4I4D @2I4I4D2D0D0I"}, {'b', 1, 6, "0L0D @2I4I4D2D0D0I"}, {'c', 1, 5.8f, "~4H4I2I0I0D2D4D4E"}, {'d', 1, 6, "4L4D @2I4I4D2D0D0I"},
    {'e', 1, 6, "0G4G ~4G4I2I0I0D2D4D4E"}, {'f', 1, 4.4f, "~3L1L1J1D 0I3I"}, {'g', 1, 6, "@2I4I4D2D0D0I 4I4C ~4C4A2A0A0B"}, {'h', 1, 6, "0L0D ~0G0I2I4I4G4D"},
    {'i', 1, 2, "0I0D 0K0L"}, {'j', 1, 3.6f, "~2I2D2A0A 2K2L"}, {'k', 1, 5.4f, "0L0D 4I0F 1G4D"}, {'l', 1, 2, "0L0D"},
    {'m', 1, 8, "0I0D ~0G0I2I3I3G3D ~3G3I5I6I6G6D"}, {'n', 1, 6, "0I0D ~0G0I2I4I4G4D"}, {'o', 1, 6, "@2I4I4D2D0D0I"}, {'p', 1, 6, "0I0A @2I4I4D2D0D0I"},
    {'q', 1, 6, "4I4A @2I4I4D2D0D0I"}, {'r', 1, 4.6f, "0I0D ~0G0I2I3I"}, {'s', 1, 5.6f, "~4H4I2I0I0G2G4G4D2D0D0E"}, {'t', 1, 4.6f, "1K1F ~1F1D3D 0I3I"},
    {'u', 1, 6, "4I4D ~0I0F0D2D4D4F"}, {'v', 1, 5.6f, "0I2D4I"}, {'w', 1, 7.6f, "0I2D3H4D6I"}, {'x', 1, 5.6f, "0I4D 0D4I"}, {'y', 1, 5.6f, "0I2D 4I1A"}, {'z', 1, 5.6f, "0I4I0D4D"},
    {'.', 1, 2.4f, "0D0E"}, {',', 1, 3, "1E0B"}, {':', 1, 2.4f, "0D0E 0H0I"}, {';', 1, 3, "1E0B 1H1I"}, {'!', 1, 2.4f, "0L0F 0D0E"},
    {'?', 1, 7.4f, "~0J0L3L6L6I3H3F 3D3E"}, {'"', 1, 3.6f, "0L0J 2L2J"}, {'\'', 1, 2, "0L0J"}, {'#', 1, 8, "1D2L 4D5L 0F6F 0I6I"},
    {'$', 1, 7.8f, "~6J6L3L0L0H3H6H6D3D0D0F 3M3C"}, {'%', 1, 8, "0D6L @1L2L2J1J0J0L @5G6G6D5D4D4G"}, {'&', 1, 8, "~6D1J1L3L4L4J0G0D3D6D6G"},
    {'(', 1, 3.6f, "~2M0K0C2A"}, {')', 1, 3.6f, "~0M2K2C0A"}, {'*', 1, 6, "2L2F 0J4H 0H4J"}, {'+', 1, 6, "0H4H 2F2J"}, {'-', 1, 6, "0H4H"},
    {'/', 1, 6.4f, "0C5M"}, {'<', 1, 6, "4J0H4F"}, {'=', 1, 6, "0G4G 0I4I"}, {'>', 1, 6, "0J4H0F"}, {'@', 1, 9, "~6D3D0D0H0L3L7L7H7F5F5H5J @4J5J5G4G2G2J"},
    {'[', 1, 3.6f, "2M0M0B2B"}, {'\\', 1, 6.4f, "0M5C"}, {']', 1, 3.6f, "0M2M2B0B"}, {'^', 1, 6, "0J2L4J"}, {'_', 1, 7, "0C6C"}, {'`', 1, 3, "0L1J"},
    {'{', 1, 4.6f, "~3M1M1J1H0H ~0H1H1E1B3B"}, {'|', 1, 2, "0M0B"}, {'}', 1, 4.6f, "~0M2M2J2H3H ~3H2H2E2B0B"}, {'~', 1, 6, "~0H1J3F4H"},
    {0xB0, 1, 4, "@1L2L2J1J0J0L"}, {0xB1, 1, 6, "0E4E 0H4H 2F2J"}, {0xD8, 1, 8, "@3L6L6H6D3D0D0H0L 0C6M"}, {0x2205, 1, 8, "@3L6L6H6D3D0D0H0L 0C6M"},
    {0xF8, 1, 6, "@2I4I4D2D0D0I 0C4J"}, {0xD7, 1, 6, "0F4J 0J4F"}, {0xF7, 1, 6, "0H4H 2F2E 2J2K"}, {0xB2, .5f, 4, "~0J0L3L6L6J3I0H 0H6H"}, {0xB3, .5f, 4, "~0K0L3L6L6J3J ~3J6J6H3H0H0I"},
    {0x20B9, 1, 7, "0L5L 0J5J ~1L4L4H1H0H 0H4D"}, {0x2220, 1, 7, "5D0D4L"}, {0x2264, 1, 6, "4K0I4G 0E4E"}, {0x2265, 1, 6, "0K4I0G 0E4E"}, {0x25A1, 1, 7, "0D5D5J0J0D"},
};
char32_t plainOf(char32_t c) {
  if (c >= 0x2010 && c <= 0x2015) return '-';
  if (c == 0x2018 || c == 0x2019) return '\'';
  if (c == 0x201C || c == 0x201D) return '"';
  if (c == 0xA0 || c == '\t') return ' ';
  if (c == 0x2300) return 0xD8;
  return c;
}

class StrokeFont : public Font {
 public:
  StrokeFont() {
    for (auto& g : kGlyphs) for (int d = 0; d < 3; ++d) paths_[d][g.c] = build(g, d);
    for (auto& g : kGlyphs) adv_[g.c] = g.adv / 8;
  }
  double advance(char32_t c) const override { auto i = adv_.find(plainOf(c)); return i == adv_.end() ? 7.0 / 8 : i->second; }
  bool stroke() const override { return true; }
  const std::vector<std::vector<P2>>& strokes(char32_t c, int d) const override {
    auto& m = paths_[std::clamp(d, 0, 2)];
    auto i = m.find(plainOf(c));
    return i == m.end() ? m.at(0x25A1) : i->second;
  }
  const std::vector<std::array<P2, 4>>& fill(char32_t, int) const override { static const std::vector<std::array<P2, 4>> none; return none; }

 private:
  static std::vector<std::vector<P2>> build(const Glyph& g, int detail) {
    std::vector<std::vector<P2>> out;
    const char* s = g.s;
    while (*s) {
      char mode = 0;
      if (*s == '~' || *s == '@') mode = *s++;
      std::vector<P2> k;
      for (; *s && *s != ' '; s += 2) k.push_back({(s[0] - '0') * g.sx / 8.0, (s[1] - 'D') / 8.0});
      if (*s == ' ') ++s;
      if (mode) k = smooth(k, mode == '@', detail == 0 ? 2 : detail == 1 ? 4 : 10);
      out.push_back(std::move(k));
    }
    return out;
  }
  static std::vector<P2> smooth(const std::vector<P2>& k, bool closed, int n) {
    std::vector<P2> out;
    const int m = int(k.size());
    auto arc = [&](P2 a, P2 c, P2 b) {
      for (int i = 0; i < n; ++i) { double t = double(i) / n, u = 1 - t; out.push_back(a * (u * u) + c * (2 * u * t) + b * (t * t)); }
    };
    if (closed) {
      for (int i = 0; i < m; ++i) arc((k[i] + k[(i + 1) % m]) * 0.5, k[(i + 1) % m], (k[(i + 1) % m] + k[(i + 2) % m]) * 0.5);
      out.push_back(out.front());
    } else {
      for (int i = 1; i + 1 < m; ++i) arc(i == 1 ? k[0] : (k[i - 1] + k[i]) * 0.5, k[i], i + 2 == m ? k[m - 1] : (k[i] + k[i + 1]) * 0.5);
      out.push_back(k.back());
    }
    return out;
  }
  std::unordered_map<char32_t, std::vector<std::vector<P2>>> paths_[3];
  std::unordered_map<char32_t, double> adv_;
};

// ---- TrueType ------------------------------------------------------------------------------------------------
class OutlineFont : public Font {
 public:
  static std::unique_ptr<OutlineFont> load(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return nullptr;
    auto o = std::make_unique<OutlineFont>();
    o->data_.assign(std::istreambuf_iterator<char>(f), {});
    if (o->data_.size() < 1000) return nullptr;
    int off = stbtt_GetFontOffsetForIndex(o->data_.data(), 0);
    if (off < 0 || !stbtt_InitFont(&o->info_, o->data_.data(), off)) return nullptr;
    int x0, y0, x1, y1;
    if (!stbtt_GetCodepointBox(&o->info_, 'H', &x0, &y0, &x1, &y1) || y1 <= 0) y1 = 1434;
    o->k_ = 1.0 / y1;
    return o;
  }
  double advance(char32_t c) const override {
    int a = 0, l = 0;
    stbtt_GetCodepointHMetrics(&info_, int(c == '\t' ? ' ' : c), &a, &l);
    return a * k_;
  }
  bool stroke() const override { return false; }
  const std::vector<std::vector<P2>>& strokes(char32_t, int) const override { static const std::vector<std::vector<P2>> none; return none; }
  const std::vector<std::array<P2, 4>>& fill(char32_t c, int d) const override {
    d = std::clamp(d, 0, 2);
    auto [it, fresh] = cache_[d].try_emplace(c);
    if (fresh) it->second = fillPieces(outline(c, d), true);
    return it->second;
  }
  std::vector<std::vector<P2>> outline(char32_t c, int d) const override {
    d = std::clamp(d, 0, 2);
    stbtt_vertex* v = nullptr;
    int n = stbtt_GetCodepointShape(&info_, int(c), &v);
    std::vector<std::vector<P2>> loops;
    const int q = d == 0 ? 2 : d == 1 ? 4 : 9;
    for (int i = 0; i < n; ++i) {
      P2 p{v[i].x * k_, v[i].y * k_};
      if (v[i].type == STBTT_vmove) { loops.push_back({p}); continue; }
      if (loops.empty()) continue;
      auto& l = loops.back();
      if (v[i].type == STBTT_vline) { l.push_back(p); continue; }
      P2 a = l.back(), c1{v[i].cx * k_, v[i].cy * k_}, c2{v[i].cx1 * k_, v[i].cy1 * k_};
      for (int j = 1; j <= q; ++j) {
        double t = double(j) / q, u = 1 - t;
        l.push_back(v[i].type == STBTT_vcurve ? a * (u * u) + c1 * (2 * u * t) + p * (t * t)
                                              : a * (u * u * u) + c1 * (3 * u * u * t) + c2 * (3 * u * t * t) + p * (t * t * t));
      }
    }
    stbtt_FreeShape(&info_, v);
    return loops;
  }

 private:
  std::vector<unsigned char> data_;
  stbtt_fontinfo info_{};
  double k_ = 1;
  mutable std::unordered_map<char32_t, std::vector<std::array<P2, 4>>> cache_[3];
};

std::string squash(std::string s) {
  s = lower(s);
  std::erase_if(s, [](unsigned char c) { return c == ' ' || c == '-' || c == '_'; });
  return s;
}
// UTF-8, whatever the font is called; string() can throw on Windows.
std::string utf8(const std::filesystem::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
// File names (without ending) to paths for every TrueType font on the computer.
const std::map<std::string, std::filesystem::path>& fontFiles() {
  static const auto files = [] {
    std::map<std::string, std::filesystem::path> m;
    std::vector<std::filesystem::path> dirs{"C:\\Windows\\Fonts", "/usr/share/fonts", "/usr/local/share/fonts", "/System/Library/Fonts", "/Library/Fonts"};
    if (const char* l = std::getenv("LOCALAPPDATA")) dirs.push_back(std::filesystem::path(l) / "Microsoft" / "Windows" / "Fonts");
    if (const char* h = std::getenv("HOME")) dirs.push_back(std::filesystem::path(h) / ".fonts"), dirs.push_back(std::filesystem::path(h) / "Library" / "Fonts");
    std::error_code ec;
    for (auto& d : dirs) {
      if (!std::filesystem::is_directory(d, ec)) continue;
      for (std::filesystem::recursive_directory_iterator i(d, std::filesystem::directory_options::skip_permission_denied, ec), e; i != e; i.increment(ec)) {
        if (ec) break;
        auto x = lower(utf8(i->path().extension()));
        if (x == ".ttf" || x == ".ttc" || x == ".otf") m.try_emplace(squash(utf8(i->path().stem())), i->path());
      }
    }
    return m;
  }();
  return files;
}
// Windows keeps some families under short file names.
const std::pair<const char*, const char*> kFamilies[] = {{"timesnewroman", "times"}, {"couriernew", "cour"}, {"calibri", "calibri"}, {"arialnarrow", "arialn"}, {"arialblack", "ariblk"},
    {"tahoma", "tahoma"}, {"verdana", "verdana"}, {"segoeui", "segoeui"}, {"centurygothic", "gothic"}, {"garamond", "gara"}, {"cambria", "cambria"}, {"georgia", "georgia"},
    {"trebuchetms", "trebuc"}, {"consolas", "consola"}, {"swis721bt", "swiss"}, {"nirmalaui", "nirmala"}, {"bookantiqua", "bkant"}, {"comicsansms", "comic"}, {"century", "century"}};
}  // namespace

const Font& strokeFont() { static const StrokeFont f; return f; }

const Font& fontNamed(const std::string& name) {
  static std::map<std::string, std::unique_ptr<OutlineFont>> open;   // null: use the stroke font
  std::string n = lower(name);
  if (auto k = n.find_last_of("/\\"); k != std::string::npos) n = n.substr(k + 1);
  auto it = open.find(n);
  if (it == open.end()) {
    std::unique_ptr<OutlineFont> f;
    std::string stem = n;
    std::string end;
    if (auto k = n.rfind('.'); k != std::string::npos && n.size() - k == 4) end = n.substr(k), stem = n.substr(0, k);
    stem = squash(stem);
    static const char* strokes[] = {"txt", "simplex", "romans", "romand", "romanc", "romant", "monotxt", "isocp", "isocpeur", "isoct", "complex", "gbenor", "gbcbig", "hztxt", "standard", ""};
    bool line = end == ".shx";
    for (auto* s : strokes) line |= end != ".ttf" && stem == s;
    if (!line) {
      auto& files = fontFiles();
      std::vector<std::string> tries{stem};
      for (auto& [fam, file] : kFamilies) if (stem == fam) tries.push_back(file);
      for (auto* s : {"arial", "liberationsansregular", "dejavusans", "helvetica", "segoeui"}) tries.push_back(s);
      for (auto& t : tries) {
        auto k = files.find(t);
        if (k != files.end() && (f = OutlineFont::load(k->second))) break;
      }
    }
    it = open.emplace(n, std::move(f)).first;
  }
  return it->second ? static_cast<const Font&>(*it->second) : strokeFont();
}

std::vector<std::string> fontNames() {
  std::vector<std::string> out{"simplex.shx", "romans.shx", "txt.shx"};
  for (auto& [k, p] : fontFiles()) out.push_back(utf8(p.filename()));
  return out;
}

// ---- words ----------------------------------------------------------------------------------------------------
std::u32string decode(const std::string& s) {
  std::u32string out;
  for (std::size_t i = 0; i < s.size();) {
    unsigned char c = (unsigned char)s[i];
    int n = c < 0x80 ? 0 : c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    char32_t v = n == 0 ? c : c & (0x3F >> n);
    ++i;
    for (; n > 0 && i < s.size(); --n, ++i) v = v << 6 | (s[i] & 0x3F);
    out.push_back(v);
  }
  return out;
}
std::string encode(char32_t c) {
  std::string s;
  if (c < 0x80) s += char(c);
  else if (c < 0x800) s += char(0xC0 | c >> 6), s += char(0x80 | (c & 63));
  else if (c < 0x10000) s += char(0xE0 | c >> 12), s += char(0x80 | (c >> 6 & 63)), s += char(0x80 | (c & 63));
  else s += char(0xF0 | c >> 18), s += char(0x80 | (c >> 12 & 63)), s += char(0x80 | (c >> 6 & 63)), s += char(0x80 | (c & 63));
  return s;
}

std::string plainText(const std::string& r, bool multi) {
  std::string out;
  for (std::size_t i = 0; i < r.size(); ++i) {
    char c = r[i];
    if (c == '%' && i + 2 < r.size() && r[i + 1] == '%') {
      char k = char(std::tolower((unsigned char)r[i + 2]));
      const char* s = k == 'c' ? "\xC3\x98" : k == 'd' ? "\xC2\xB0" : k == 'p' ? "\xC2\xB1" : k == '%' ? "%" : k == 'u' || k == 'o' || k == 'k' ? "" : nullptr;
      if (s) { out += s; i += 2; continue; }
      if (std::isdigit((unsigned char)r[i + 2]) && i + 4 < r.size() && std::isdigit((unsigned char)r[i + 3]) && std::isdigit((unsigned char)r[i + 4])) {
        out += encode(char32_t(std::stoi(r.substr(i + 2, 3))));
        i += 4;
        continue;
      }
    }
    if (c == '\\' && i + 6 < r.size() && (r[i + 1] == 'U' || r[i + 1] == 'u') && r[i + 2] == '+') {
      out += encode(char32_t(std::strtoul(r.substr(i + 3, 4).c_str(), nullptr, 16)));
      i += 6;
      continue;
    }
    if (!multi) { out += c; continue; }
    if (c == '{' || c == '}') continue;
    if (c == '^' && i + 1 < r.size()) { char k = r[++i]; if (k == 'I') out += ' '; else if (k == 'J') out += '\n'; continue; }
    if (c != '\\' || i + 1 >= r.size()) { out += c; continue; }
    char k = r[++i];
    switch (k) {
      case 'P': case 'X': case 'N': out += '\n'; break;
      case '~': out += ' '; break;
      case '\\': case '{': case '}': out += k; break;
      case 'L': case 'l': case 'O': case 'o': case 'K': case 'k': break;
      case 'S': {
        std::size_t e = r.find(';', i);
        std::string s = r.substr(i + 1, e == std::string::npos ? std::string::npos : e - i - 1);
        for (char& q : s) if (q == '#' || q == '^') q = '/';
        if (!s.empty() && !out.empty() && std::isdigit((unsigned char)out.back()) && std::isdigit((unsigned char)s[0])) out += ' ';   // 4 1/2, not 41/2
        out += s;
        i = e == std::string::npos ? r.size() : e;
        break;
      }
      case 'A': case 'C': case 'c': case 'f': case 'F': case 'H': case 'Q': case 'T': case 'W': case 'p': {
        std::size_t e = r.find(';', i);
        i = e == std::string::npos ? r.size() : e;
        break;
      }
      default: out += k;
    }
  }
  return out;
}
std::string rawText(const std::string& p, bool multi) {
  std::string out;
  for (std::size_t i = 0; i < p.size(); ++i) {
    char c = p[i];
    if (multi && c == '\n') out += "\\P";
    else if (multi && (c == '\\' || c == '{' || c == '}')) out += '\\', out += c;
    else out += c;
  }
  return out;
}

double textWidth(const std::string& s, const TextStyleDef& st, double h) {
  auto& f = fontNamed(st.font);
  double w = 0;
  for (char32_t c : decode(s)) w += f.advance(c);
  return w * h * st.widthFactor;
}

bool ownFont(const std::string& style, TextStyleDef& out) {
  const auto bar = style.find('|');
  if (style.empty() || style[0] != '\x02' || bar == std::string::npos) return false;
  out.font = style.substr(1, bar - 1);
  out.oblique = std::atof(style.c_str() + bar + 1);
  return true;
}

TextLayout layoutText(const Entity& e, const Tables& t) {
  TextLayout L;
  static const TextStyleDef plain{"", "txt.shx"};
  auto* st = t.textStyleDef(e.style);
  TextStyleDef own;
  if (!st && ownFont(e.style, own)) st = &own;
  if (!st) st = t.textStyles.empty() ? &plain : &t.textStyles[0];
  L.font = &fontNamed(st->font);
  L.height = e.height;
  L.widthFactor = (e.type == EType::MText ? st->widthFactor : 1) * e.widthFactor;
  L.oblique = st->oblique;
  const std::string& src = e.type == EType::AttDef && !e.attribs.empty() ? e.attribs[0].tag : e.text;
  const double k = L.height * L.widthFactor;
  auto width = [&](const std::u32string& s) { double w = 0; for (char32_t c : s) w += L.font->advance(c); return w * k; };
  std::u32string cur;
  auto flush = [&] { TextLayout::Line l; l.s = cur; l.w = width(cur); L.lines.push_back(std::move(l)); cur.clear(); };
  const bool wrap = e.type == EType::MText && e.boxWidth > 0;
  std::u32string word;
  auto endWord = [&] {
    if (wrap && !cur.empty() && !word.empty()) {
      std::u32string all = cur + word;
      while (!all.empty() && all.back() == ' ') all.pop_back();
      if (width(all) > e.boxWidth * 1.0001) { while (!cur.empty() && cur.back() == ' ') cur.pop_back(); flush(); }
    }
    cur += word;
    word.clear();
  };
  for (char32_t c : decode(src)) {
    if (c == '\r') continue;
    if (c == '\n') { endWord(); flush(); continue; }
    word.push_back(c);
    if (c == ' ') endWord();
  }
  endWord();
  flush();
  // Lines stand 5/3 of the letter height apart, as in other drafting programs.
  const double step = L.height * 5 / 3;
  double W = 0;
  for (auto& l : L.lines) W = std::max(W, l.w);
  const double H = L.height + step * double(L.lines.size() - 1);
  double x0 = 0, y0 = 0;
  int col = 0;
  if (e.type == EType::Text || e.type == EType::AttDef) {
    int a = e.attach;
    col = a > 0 ? (a - 1) % 3 : 0;
    int row = a > 0 ? (a - 1) / 3 : 2;
    y0 = row == 0 ? -L.height : row == 1 ? -L.height / 2 : 0;
  } else {
    int a = std::clamp(e.attach, 1, 9);
    col = (a - 1) % 3;
    int row = (a - 1) / 3;
    y0 = (row == 0 ? 0 : row == 1 ? H / 2 : H) - L.height;
  }
  for (std::size_t i = 0; i < L.lines.size(); ++i) {
    auto& l = L.lines[i];
    l.x = x0 - (col == 0 ? 0 : col == 1 ? l.w / 2 : l.w);
    l.y = y0 - step * double(i);
    L.box.add(P2{l.x, l.y - L.height * 0.2});
    L.box.add(P2{l.x + std::max(l.w, L.height * 0.1), l.y + L.height});
  }
  L.place = Xform::move(e.p()) * Xform::rotate({}, e.rotation);
  return L;
}

// ---- filling --------------------------------------------------------------------------------------------------
std::vector<std::array<P2, 4>> fillPieces(const std::vector<std::vector<P2>>& loops, bool nonzero) {
  struct Edge { P2 a, b; int dir; };                                // a below b
  std::vector<Edge> E;
  std::vector<double> ys;
  for (auto& l : loops) {
    if (l.size() < 3) continue;
    for (std::size_t i = 0; i < l.size(); ++i) {
      P2 a = l[i], b = l[(i + 1) % l.size()];
      if (a.y == b.y) continue;
      E.push_back(a.y < b.y ? Edge{a, b, 1} : Edge{b, a, -1});
      ys.push_back(a.y);
      ys.push_back(b.y);
    }
  }
  std::vector<std::array<P2, 4>> out;
  if (E.empty()) return out;
  std::sort(ys.begin(), ys.end());
  double tol = (ys.back() - ys.front()) * 1e-9;
  ys.erase(std::unique(ys.begin(), ys.end(), [&](double a, double b) { return b - a <= tol; }), ys.end());
  std::sort(E.begin(), E.end(), [](auto& a, auto& b) { return a.a.y < b.a.y; });
  auto xAt = [](const Edge& e, double y) { return e.a.x + (e.b.x - e.a.x) * std::clamp((y - e.a.y) / (e.b.y - e.a.y), 0.0, 1.0); };
  struct Open { const Edge *l, *r; double y0; };
  std::vector<Open> open, now;
  std::vector<const Edge*> act;
  std::size_t next = 0;
  auto close = [&](const Open& o, double y) { out.push_back({P2{xAt(*o.l, o.y0), o.y0}, P2{xAt(*o.r, o.y0), o.y0}, P2{xAt(*o.r, y), y}, P2{xAt(*o.l, y), y}}); };
  for (std::size_t b = 0; b + 1 < ys.size(); ++b) {
    double y0 = ys[b], y1 = ys[b + 1], m = (y0 + y1) / 2;
    std::erase_if(act, [&](const Edge* e) { return e->b.y <= m; });
    while (next < E.size() && E[next].a.y < m) { if (E[next].b.y > m) act.push_back(&E[next]); ++next; }
    std::sort(act.begin(), act.end(), [&](const Edge* p, const Edge* q) { return xAt(*p, m) < xAt(*q, m); });
    now.clear();
    int w = 0;
    const Edge* from = nullptr;
    for (auto* e : act) {
      int was = w;
      w += nonzero ? e->dir : (w ? -1 : 1);
      if (!was && w) from = e;
      else if (was && !w && from) now.push_back({from, e, y0});
    }
    // A piece goes on upwards while the same two sides bound it.
    for (auto& o : open) {
      bool kept = false;
      for (auto& n : now) if (n.l == o.l && n.r == o.r) n.y0 = o.y0, kept = true;
      if (!kept) close(o, y0);
    }
    open = now;
  }
  for (auto& o : open) close(o, ys.back());
  return out;
}

}  // namespace ak::draft
