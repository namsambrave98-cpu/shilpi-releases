#include <akriti/draft/text.hpp>
#include <akriti/draft/shx.hpp>
#include <akriti/annotation.hpp>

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
#include <mutex>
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
    {0x20B9, 1, 7, "0L5L 0J5J ~1L4L4H1H0H 0H4D"}, {0x2220, 1, 7, "5D0D4L"}, {0x2264, 1, 6, "4K0I4G 0E4E"}, {0x2265, 1, 6, "0K4I0G 0E4E"}, {0x25A1, 1, 7, "0D5D5J0J0D"}, {0x2312, 1, 8, "~0G1K5K6G"},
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
  bool has(char32_t c) const { return adv_.count(plainOf(c)) > 0; }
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

const StrokeFont& ownStrokes() { static const StrokeFont f; return f; }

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
    if (borrowed(c)) return ownStrokes().advance(c);
    int a = 0, l = 0;
    stbtt_GetCodepointHMetrics(&info_, int(c == '\t' ? ' ' : c), &a, &l);
    return a * k_;
  }
  bool stroke() const override { return false; }
  const std::vector<std::vector<P2>>& strokes(char32_t, int) const override { static const std::vector<std::vector<P2>> none; return none; }
  const std::vector<std::array<P2, 4>>& fill(char32_t c, int d) const override {
    d = std::clamp(d, 0, 2);
    const std::lock_guard<std::mutex> g(lock_);   // a file may be written beside the window; what is in the map stays where it is
    auto [it, fresh] = cache_[d].try_emplace(c);
    if (fresh && borrowed(c)) for (auto& b : outline(c, d)) it->second.push_back({b[0], b[1], b[2], b[3]});
    else if (fresh) it->second = fillPieces(outline(c, d), true);
    return it->second;
  }
  std::vector<std::vector<P2>> outline(char32_t c, int d) const override {
    d = std::clamp(d, 0, 2);
    if (borrowed(c)) {                                       // each stroke as a bar as thick as a letter's
      std::vector<std::vector<P2>> bars;
      for (auto& s : ownStrokes().strokes(c, d)) for (std::size_t i = 0; i + 1 < s.size(); ++i) {
        const P2 u = (s[i + 1] - s[i]).unit() * 0.055, n = u.perp();
        bars.push_back({s[i] - u - n, s[i + 1] + u - n, s[i + 1] + u + n, s[i] - u + n});
      }
      return bars;
    }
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
  // Signs such as the arc of an arc length, which most fonts (Arial too) have no letter for.
  bool borrowed(char32_t c) const { return c > 0x2000 && stbtt_FindGlyphIndex(&info_, int(c)) == 0 && ownStrokes().has(c); }

  std::vector<unsigned char> data_;
  stbtt_fontinfo info_{};
  double k_ = 1;
  mutable std::mutex lock_;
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
// Folders with shape fonts (.shx): those of the drawings that were opened, newest first, then those of the drafting
// programs on this computer. Only looked through when a drawing asks for such a font.
std::vector<std::filesystem::path> gFontFolders;
const std::vector<std::filesystem::path>& programFonts() {
  static const auto dirs = [] {
    namespace fs = std::filesystem;
    std::vector<fs::path> out, roots;
    std::error_code ec;
    if (const char* l = std::getenv("AKRITI_FONTS")) out.emplace_back(l);
    for (const char* v : {"ProgramW6432", "ProgramFiles"}) if (const char* l = std::getenv(v)) roots.emplace_back(l);
    for (auto& r : roots) for (const char* maker : {"Gstarsoft", "Autodesk", "ZWSOFT", "Bricsys"}) {
      if (!fs::is_directory(r / maker, ec)) continue;
      for (fs::directory_iterator i(r / maker, fs::directory_options::skip_permission_denied, ec), e; !ec && i != e; i.increment(ec))
        if (fs::is_directory(i->path() / "Fonts", ec) && std::find(out.begin(), out.end(), i->path() / "Fonts") == out.end()) out.push_back(i->path() / "Fonts");
    }
    return out;
  }();
  return dirs;
}
// The file by its name, whatever its case.
std::unique_ptr<Font> shapeFont(const std::string& stem) {
  namespace fs = std::filesystem;
  if (stem.empty() || stem.size() > 200 || stem.find_first_of(":*?\"<>|") != std::string::npos) return nullptr;
  auto dirs = gFontFolders;
  dirs.insert(dirs.end(), programFonts().begin(), programFonts().end());
  for (auto& d : dirs) {
    std::error_code ec;
    int seen = 0;
    for (fs::directory_iterator i(d, fs::directory_options::skip_permission_denied, ec), e; !ec && i != e && seen < 20000; i.increment(ec), ++seen) {
      if (lower(utf8(i->path().filename())) != stem + ".shx") continue;
      std::ifstream f(i->path(), std::ios::binary);
      if (f) if (auto q = shxFont({std::istreambuf_iterator<char>(f), {}})) return q;
    }
  }
  return nullptr;
}
// Windows keeps some families under short file names.
const std::pair<const char*, const char*> kFamilies[] = {{"timesnewroman", "times"}, {"couriernew", "cour"}, {"calibri", "calibri"}, {"arialnarrow", "arialn"}, {"arialblack", "ariblk"},
    {"tahoma", "tahoma"}, {"verdana", "verdana"}, {"segoeui", "segoeui"}, {"centurygothic", "gothic"}, {"garamond", "gara"}, {"cambria", "cambria"}, {"georgia", "georgia"},
    {"trebuchetms", "trebuc"}, {"consolas", "consola"}, {"swis721bt", "swiss"}, {"nirmalaui", "nirmala"}, {"bookantiqua", "bkant"}, {"comicsansms", "comic"}, {"century", "century"}};
// A family's name (squashed) to the file names it may be kept under, "Trebuchet MS Bold" included.
std::vector<std::string> fileNamesOf(const std::string& stem) {
  std::vector<std::string> out{stem};
  for (auto& [fam, file] : kFamilies)
    if (stem == fam) out.push_back(file);
  if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, "bold") == 0) {
    std::vector<std::string> bases{stem.substr(0, stem.size() - 4)};
    for (auto& [fam, file] : kFamilies)
      if (bases[0] == fam) bases.push_back(file);
    for (auto& b : bases)
      for (auto* e : {"bd", "b", "bold"}) out.push_back(b + e);
    if (bases[0] == "arial") out.push_back("liberationsansbold");
  }
  return out;
}
}  // namespace

const Font& strokeFont() { return ownStrokes(); }

namespace {
std::map<std::string, std::unique_ptr<Font>> gOpen;   // null: use the stroke font
std::mutex gFontLock;                                 // for it and gFontFolders; an open font is never closed again
}  // namespace

const Font& fontNamed(const std::string& name) {
  const std::lock_guard<std::mutex> g(gFontLock);
  auto& open = gOpen;
  std::string n = lower(name);
  if (auto k = n.find_last_of("/\\"); k != std::string::npos) n = n.substr(k + 1);
  auto it = open.find(n);
  if (it == open.end()) {
    std::unique_ptr<Font> f;
    std::string stem = n;
    std::string end;
    if (auto k = n.rfind('.'); k != std::string::npos && n.size() - k == 4) end = n.substr(k), stem = n.substr(0, k);
    const std::string file = stem;
    stem = squash(stem);
    static const char* strokes[] = {"txt", "simplex", "romans", "romand", "romanc", "romant", "monotxt", "isocp", "isocpeur", "isoct", "complex", "gbenor", "gbcbig", "hztxt", "standard", ""};
    bool line = end == ".shx";
    for (auto* s : strokes) line |= end != ".ttf" && stem == s;
    if (line) f = shapeFont(file);
    else {
      auto& files = fontFiles();
      std::vector<std::string> tries = fileNamesOf(stem);
      if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, "bold") == 0)
        for (auto* s : {"arialbd", "liberationsansbold", "dejavusansbold"}) tries.push_back(s);
      for (auto* s : {"arial", "liberationsansregular", "dejavusans", "helvetica", "segoeui"}) tries.push_back(s);
      for (auto& t : tries) {
        auto k = files.find(t);
        if (k != files.end() && (f = OutlineFont::load(k->second))) break;
      }
    }
    it = open.emplace(n, std::move(f)).first;
  }
  return it->second ? *it->second : strokeFont();
}

void addFontFolder(const std::string& utf8Path) {
  if (utf8Path.empty()) return;
  const std::filesystem::path d(std::u8string(utf8Path.begin(), utf8Path.end()));
  const std::lock_guard<std::mutex> g(gFontLock);
  if (!gFontFolders.empty() && gFontFolders.front() == d) return;
  std::erase(gFontFolders, d);
  gFontFolders.insert(gFontFolders.begin(), d);
  if (gFontFolders.size() > 16) gFontFolders.pop_back();
  std::erase_if(gOpen, [](auto& f) { return !f.second; });   // the ones not found yet may be here
}

bool fontThere(const std::string& name) {
  std::string stem = lower(name);
  if (auto k = stem.rfind('.'); k != std::string::npos && stem.size() - k == 4) {
    if (stem.substr(k) == ".shx") return true;
    stem.resize(k);
  }
  stem = squash(stem);
  auto& files = fontFiles();
  if (stem.empty() || stem == "arial" || stem == "arialbold" || stem == "simplex" || stem == "romans" || stem == "txt") return true;
  for (auto& t : fileNamesOf(stem))
    if (files.count(t)) return true;
  return false;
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

std::string plainText(const std::string& r, bool multi, std::vector<std::size_t>* from, std::vector<std::size_t>* till) {
  std::string out;
  std::size_t begin = 0;
  auto note = [&](std::size_t end) { if (from) from->resize(out.size(), begin); if (till) till->resize(out.size(), end); };
  for (std::size_t i = 0; i < r.size(); ++i) {
    note(i);
    begin = i;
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
  note(r.size());
  return out;
}
std::string rawText(const std::string& p, bool multi, bool signs) {
  std::string out;
  for (std::size_t i = 0; i < p.size(); ++i) {
    char c = p[i];
    // Signs by the codes that every font of a drafting program knows, also those without the letters.
    if (signs && c == '\xC3' && i + 1 < p.size() && p[i + 1] == '\x98') { out += "%%c"; ++i; continue; }
    if (signs && c == '\xC2' && i + 1 < p.size() && (p[i + 1] == '\xB0' || p[i + 1] == '\xB1')) { out += p[i + 1] == '\xB0' ? "%%d" : "%%p"; ++i; continue; }
    if (multi && c == '\n') out += "\\P";
    else if (multi && (c == '\\' || c == '{' || c == '}')) out += '\\', out += c;
    else out += c;
  }
  return out;
}

void changeWords(Entity& e, const std::string& words) {
  const bool multi = e.type != EType::Text;
  const std::string was = std::exchange(e.text, words);
  if (e.raw.empty() || was == words) return;
  std::vector<std::size_t> from, till;
  std::string raw = std::exchange(e.raw, "");
  if (plainText(raw, multi, &from, &till) != was) return;
  std::size_t a = 0, b = 0;                                // how much is the same at the start and at the end
  while (a < was.size() && a < words.size() && was[a] == words[a]) ++a;
  while (b < was.size() - a && b < words.size() - a && was[was.size() - 1 - b] == words[words.size() - 1 - b]) ++b;
  auto inside = [](const std::string& s, std::size_t i) { return i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80; };
  while (a > 0 && (inside(was, a) || inside(words, a))) --a;
  while (b > 0 && (inside(was, was.size() - b) || inside(words, words.size() - b))) --b;
  // What one code stands for goes as a whole: a fraction, a sign.
  auto tied = [&](std::size_t i) { return i > 0 && i < was.size() && from[i] == from[i - 1]; };
  while (a > 0 && tied(a)) --a;
  while (b > 0 && tied(was.size() - b)) --b;
  const std::size_t end = was.size() - b;
  const std::string now = rawText(words.substr(a, words.size() - a - b), multi);
  if (a < end) raw.replace(from[a], till[end - 1] - from[a], now);
  else raw.insert(a > 0 ? till[a - 1] : was.empty() ? raw.size() : from[0], now);
  int open = 0;
  bool good = plainText(raw, multi) == words;
  if (multi) for (std::size_t i = 0; i < raw.size() && good; ++i) {
    if (raw[i] == '\\') ++i;
    else if (raw[i] == '{') ++open;
    else if (raw[i] == '}' && --open < 0) good = false;
  }
  if (good && open == 0) e.raw = raw;
}

void typeWords(Entity& e, const std::string& typed) {
  bool codes = false;
  if (e.type == EType::MText) for (std::size_t i = 0; i + 1 < typed.size() && !codes; ++i) {
    if (typed[i] != '\\' || !std::strchr("SACcfFHWQTp", typed[i + 1])) continue;
    const auto end = typed.find_first_of(";\\\n", i + 2);
    codes = end != std::string::npos && typed[end] == ';' && end > i + 2 && end < i + 82;
  }
  if (!codes) {
    if (typed.find("%%") == std::string::npos) return changeWords(e, typed);
    // %%c %%d %%p for signs, %%u and %%o for lines under and over it.
    const bool multi = e.type != EType::Text && e.type != EType::AttDef;
    const std::string own = rawText(typed, multi, false), words = plainText(own, multi);
    if (!e.raw.empty()) return changeWords(e, words);
    e.text = words;
    // Codes for signs only: the words hold them all.
    for (std::size_t i = own.find("%%"); i != std::string::npos; i = own.find("%%", i + 3))
      if (i + 2 < own.size() && !std::strchr("cCdDpP", own[i + 2])) { e.raw = own; break; }
    return;
  }
  std::string raw;
  for (char c : typed) if (c == '\n') raw += "\\P"; else raw += c;
  e.raw = raw, e.text = plainText(raw, true);
}

// ---- text with formatting codes ---------------------------------------------------------------------------------
// The way paragraphs, tabs and stacked figures are laid out follows CADCraft's mtext.rs and para.rs,
// Copyright (c) 2026 ArtCraft Team and the CADCraft contributors, MIT or Apache-2.0; see THIRD_PARTY_LICENSES.md.
namespace {
struct Look {
  const Font* font = nullptr;
  double height = 1, width = 1, oblique = 0, spread = 1;
  int color = -1;
  std::optional<std::uint32_t> trueColor;
  bool under = false, over = false, through = false;
  int stack = 1;                                           // figures of a tolerance: on the line, in the middle, at the top
  bool operator==(const Look&) const = default;
};
struct Para { double first = 0, left = 0, right = 0, before = 0, after = 0; char align = 0; std::vector<std::pair<double, char>> tabs; };
struct Piece { std::u32string a, b; char bar = 0; Look look; };                    // bar: / # ^ between a and b
struct Bit { enum Kind { Word, Space, Tab, End, Column } kind = Word; std::vector<Piece> word; Look look; std::size_t para = 0; };
struct Rich { std::vector<Bit> bits; std::vector<Para> paras{Para{}}; };

double value(const std::string& s, bool& good) {
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  good = end != s.c_str() && std::isfinite(v) && std::fabs(v) < 1e9;
  return good ? v : 0;
}
const Font& family(const std::string& code, bool& lean) {
  Annotation a;
  std::string name = code.substr(0, code.find('|'));
  lean = false;
  if (name.size() > 4 && lower(name.substr(name.size() - 4)) == ".shx") return fontNamed(name);
  a.overrides["Font"] = name;
  a.overrides["Bold"] = code.find("|b1") != std::string::npos ? "Yes" : "No";
  a.overrides["Italic"] = code.find("|i1") != std::string::npos ? "Yes" : "No";
  const std::string file = annotation::fontFile(a, lean);
  return fontNamed(file.find('.') == std::string::npos ? file + ".ttf" : file);
}
void paragraph(Para& p, const std::string& code) {
  bool tabs = false;
  std::size_t i = 0;
  while (i <= code.size()) {
    std::size_t e = code.find(',', i);
    if (e == std::string::npos) e = code.size();
    std::string q = code.substr(i, e - i);
    i = e + 1;
    while (!q.empty() && (q[0] == ' ' || q[0] == 'x')) q.erase(0, 1);
    if (q.empty()) continue;
    char k = q[0];
    bool good = false;
    if (k == 't') { tabs = true; p.tabs.clear(); q.erase(0, 1); if (q.empty()) continue; k = q[0]; }
    if (tabs && (k == 'c' || k == 'r' || k == 'd' || k == '.' || std::isdigit((unsigned char)k))) {
      const bool kind = std::isalpha((unsigned char)k);
      const double v = value(kind ? q.substr(1) : q, good);
      if (good && v >= 0 && p.tabs.size() < 64) p.tabs.push_back({v, kind ? k : 'l'});
      continue;
    }
    tabs = false;
    const double v = value(q.substr(1), good);
    if (k == 'i') p.first = v;
    else if (k == 'l') p.left = std::max(v, 0.0);
    else if (k == 'r') p.right = std::max(v, 0.0);
    else if (k == 'b') p.before = std::max(v, 0.0);
    else if (k == 'a') p.after = std::max(v, 0.0);
    else if (k == 'q') p.align = q.size() > 1 && std::strchr("lcrjd", q[1]) ? q[1] : 0;
  }
  std::sort(p.tabs.begin(), p.tabs.end());
}

Rich readRich(const std::string& r, bool multi, const Look& base) {
  Rich out;
  Look now = base;
  std::vector<Look> kept;
  std::vector<Piece> word;
  std::size_t para = 0;
  auto end = [&] { if (!word.empty()) { Bit b; b.word = std::move(word); b.look = now; b.para = para; out.bits.push_back(std::move(b)); } word.clear(); };
  auto mark = [&](Bit::Kind k) { end(); Bit b; b.kind = k; b.look = now; b.para = para; out.bits.push_back(std::move(b)); };
  auto put = [&](char32_t c) {
    if (c == '\r') return;
    if (c == '\n') return mark(Bit::End);
    if (c == ' ') return mark(Bit::Space);
    if (c == '\t') return mark(multi ? Bit::Tab : Bit::Space);
    if (word.empty() || word.back().bar || !(word.back().look == now)) { Piece p; p.look = now; word.push_back(std::move(p)); }
    word.back().a.push_back(c);
  };
  auto words = [&](const std::string& s) { for (char32_t c : decode(s)) put(c); };
  for (std::size_t i = 0; i < r.size(); ++i) {
    const char c = r[i];
    if (c == '%' && i + 2 < r.size() && r[i + 1] == '%') {
      const char k = char(std::tolower((unsigned char)r[i + 2]));
      if (k == 'u') { now.under = !now.under; i += 2; continue; }
      if (k == 'o') { now.over = !now.over; i += 2; continue; }
      if (k == 'k') { now.through = !now.through; i += 2; continue; }
      const bool number = std::isdigit((unsigned char)k) && i + 4 < r.size() && std::isdigit((unsigned char)r[i + 3]) && std::isdigit((unsigned char)r[i + 4]);
      if (k == 'c' || k == 'd' || k == 'p' || k == '%' || number) {
        const std::size_t n = number ? 5 : 3;
        words(plainText(r.substr(i, n), false));
        i += n - 1;
        continue;
      }
    }
    if (c == '\\' && i + 6 < r.size() && (r[i + 1] == 'U' || r[i + 1] == 'u') && r[i + 2] == '+') { words(plainText(r.substr(i, 7), false)); i += 6; continue; }
    if (!multi || (c != '\\' && c != '{' && c != '}' && c != '^') || i + 1 >= r.size()) {
      if (multi && (c == '{' || c == '}')) { if (c == '}' && !kept.empty()) now = kept.back(), kept.pop_back(); continue; }
      std::size_t n = 1;
      while (i + n < r.size() && ((unsigned char)r[i + n] & 0xC0) == 0x80) ++n;
      words(r.substr(i, n));
      i += n - 1;
      continue;
    }
    if (c == '{') { if (kept.size() < 256) kept.push_back(now); continue; }
    if (c == '}') { if (!kept.empty()) now = kept.back(), kept.pop_back(); continue; }
    const char k = r[++i];
    if (c == '^') { if (k == 'I') put('\t'); else if (k == 'J') put('\n'); continue; }
    switch (k) {
      case 'P': case 'X': mark(Bit::End); break;
      case 'N': mark(Bit::Column); break;
      case '~': if (word.empty() || word.back().bar || !(word.back().look == now)) { Piece p; p.look = now; word.push_back(std::move(p)); } word.back().a.push_back(0xA0); break;
      case '\\': case '{': case '}': put(char32_t(k)); break;
      case 'L': now.under = true; break;
      case 'l': now.under = false; break;
      case 'O': now.over = true; break;
      case 'o': now.over = false; break;
      case 'K': now.through = true; break;
      case 'k': now.through = false; break;
      case 'A': case 'C': case 'c': case 'f': case 'F': case 'H': case 'Q': case 'S': case 'T': case 'W': case 'p': {
        std::size_t e = r.find(';', i);
        const std::string a = r.substr(i + 1, e == std::string::npos ? std::string::npos : e - i - 1);
        i = e == std::string::npos ? r.size() : e;
        bool good = false;
        const bool times = !a.empty() && (a.back() == 'x' || a.back() == 'X');
        if (k == 'S') {
          Piece p;
          p.look = now;
          std::string part[2];
          int n = 0;
          for (std::size_t q = 0; q < a.size(); ++q) {
            if (a[q] == '\\' && q + 1 < a.size()) { part[n] += a[++q]; continue; }
            if (!n && std::strchr("/#^", a[q])) { p.bar = a[q]; n = 1; if (a[q] == '^' && q + 1 < a.size() && a[q + 1] == ' ') ++q; continue; }
            part[n] += a[q];
          }
          if (!n) p.bar = '/';
          p.a = decode(plainText(part[0], false)), p.b = decode(plainText(part[1], false));
          word.push_back(std::move(p));
        } else if (k == 'p') {
          Para q = out.paras[para];
          paragraph(q, a);
          if (out.paras.size() < 10000) out.paras.push_back(q), para = out.paras.size() - 1;
        } else if (k == 'f' || k == 'F') {
          if (a.empty() || a[0] == '|') break;
          bool lean;
          now.font = &family(a, lean);
          now.oblique = lean ? 12 * kPi / 180 : 0;
        } else if (const double v = value(a, good); good) {
          if (k == 'H' && v > 0) now.height = std::clamp(times ? now.height * v : v, base.height * 1e-3, base.height * 1e3);
          else if (k == 'W' && v > 0) now.width = std::clamp(times ? now.width * v : v, 0.01, 100.0);
          else if (k == 'T' && v > 0) now.spread = std::clamp(times ? now.spread * v : v, 0.75, 4.0);
          else if (k == 'Q' && std::fabs(v) < 85) now.oblique = v * kPi / 180;
          else if (k == 'A' && v >= 0 && v <= 2) now.stack = int(v);
          else if (k == 'C') now.trueColor.reset(), now.color = v >= 1 && v <= 256 ? int(v) : v == 0 ? kByBlock : -1;
          else if (k == 'c' && v >= 0) { const auto n = std::uint32_t(v); now.trueColor = (n & 255) << 16 | (n & 0xFF00) | (n >> 16 & 255); now.color = 7; }   // blue comes first there
        }
        break;
      }
      default: put('\\'), put(char32_t((unsigned char)k)); break;
    }
  }
  end();
  return out;
}

double across(const std::u32string& s, const Look& k, double size, bool last) {
  double w = 0;
  for (std::size_t i = 0; i < s.size(); ++i) w += k.font->advance(s[i]) * (last && i + 1 == s.size() ? 1 : k.spread);
  return w * size * k.width;
}
constexpr double kStack = 0.7;                             // figures of a fraction, against the letters beside it
double across(const Piece& p) {
  const Look& k = p.look;
  if (!p.bar) return across(p.a, k, k.height, false);
  const double a = across(p.a, k, k.height * kStack, true), b = across(p.b, k, k.height * kStack, true);
  return (p.bar == '#' ? a + b + k.height * 0.5 : std::max(a, b)) + k.height * 0.1;
}

// Lays a text with formatting out into L, which knows its place, font and height.
void layoutRich(TextLayout& L, const Entity& e, const std::string& raw) {
  const bool multi = e.type != EType::Text;
  Look base;
  base.font = L.font, base.height = L.height, base.width = L.widthFactor, base.oblique = L.oblique;
  const Rich text = readRich(raw, multi, base);
  struct Set { const Piece* p = nullptr; double x = 0, w = 0; std::size_t space = 0; };
  struct Row { std::vector<Set> set; double w = 0, tall = 0; std::u32string s; std::size_t para = 0; bool first = true, last = false; int spaces = 0; };
  std::vector<Row> rows;
  Row row;
  bool fresh = true;                                       // the next row starts a paragraph
  double gap = 0;                                          // spaces that count once a word follows
  int gaps = 0;
  const double box = multi ? e.boxWidth : 0;
  auto indent = [&](const Para& p, bool first) { return p.left + (first ? p.first : 0); };
  auto start = [&](std::size_t para) { row = Row{}; row.para = para; row.first = fresh; row.w = indent(text.paras[para], fresh); fresh = false; gap = 0, gaps = 0; };
  auto done = [&](bool last, const Look& k) { row.last = last; if (row.set.empty()) row.tall = k.height; rows.push_back(std::move(row)); };
  char tab = 0;                                            // what follows ends at, or lies about, a stop
  double stop = 0;
  std::size_t tabbed = 0;
  auto settle = [&] {
    if (!tab) return;
    double from = tabbed < row.set.size() ? row.set[tabbed].x : row.w, w = row.w - from;
    const double to = std::max(from, tab == 'c' ? stop - w / 2 : stop - w), d = to - from;
    for (std::size_t i = tabbed; i < row.set.size(); ++i) row.set[i].x += d;
    row.w += d;
    tab = 0;
  };
  start(0);
  bool begun = false;
  for (auto& b : text.bits) {
    if (!begun) { row.para = b.para, row.w = indent(text.paras[b.para], row.first); begun = true; }
    const Para& p = text.paras[row.para];
    if (b.kind == Bit::End || b.kind == Bit::Column) {
      settle();
      done(true, b.look);
      fresh = true;
      start(b.para);
      begun = false;
    } else if (b.kind == Bit::Space) {
      gap += b.look.font->advance(' ') * b.look.height * b.look.width * b.look.spread;
      ++gaps;
      row.s.push_back(' ');
    } else if (b.kind == Bit::Tab) {
      settle();
      row.w += gap, gap = 0, gaps = 0;
      row.s.push_back(' ');
      double to = -1;
      for (auto& [at, kind] : p.tabs) if (at > row.w + 1e-9) { to = at, tab = kind == 'l' ? 0 : kind; break; }
      if (to < 0) { const double every = 4 * L.height; to = p.left > row.w + 1e-9 ? p.left : (std::floor(row.w / every + 1e-9) + 1) * every; }
      if (tab) stop = to, tabbed = row.set.size();
      else row.w = to;
    } else {
      double w = 0;
      for (auto& q : b.word) w += across(q);
      // The space after a letter that is spread does not push a word onto the next line.
      const double edge = box > 0 ? box - p.right : 0;
      if (edge > 0 && !row.set.empty() && row.w + gap + w > edge * 1.0001 + 1e-9) {
        settle();
        while (!row.s.empty() && row.s.back() == ' ') row.s.pop_back();
        const std::size_t para = row.para;
        done(false, b.look);
        start(para);
        begun = true;
      }
      row.w += gap;
      if (!row.set.empty()) row.spaces += gaps;
      gap = 0, gaps = 0;
      for (auto& q : b.word) {
        const double k = across(q);
        row.set.push_back({&q, row.w, k, std::size_t(row.spaces)});
        row.w += k;
        row.tall = std::max(row.tall, q.look.height);
        row.s += q.a;
        if (q.bar) row.s.push_back('/'), row.s += q.b;
      }
    }
  }
  settle();
  done(true, text.bits.empty() ? base : text.bits.back().look);
  // Heights of the lines, then where they start.
  std::vector<double> ys;
  double y = 0, W = 0;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const Para& p = text.paras[rows[i].para];
    if (i) y -= rows[i].tall * 5 / 3; else y -= rows[i].tall;
    if (rows[i].first && i) y -= p.before * L.height;
    ys.push_back(y);
    if (rows[i].last && i + 1 < rows.size()) y -= p.after * L.height;
    W = std::max(W, rows[i].w + p.right);
  }
  if (box > 0) W = box;
  const double H = -y;
  int col = 0;
  double top;
  if (multi) {
    const int a = std::clamp(e.attach, 1, 9);
    col = (a - 1) % 3;
    top = (a - 1) / 3 == 0 ? 0 : (a - 1) / 3 == 1 ? H / 2 : H;
  } else {
    const int a = e.attach, line = a > 0 ? (a - 1) / 3 : 2;
    col = a > 0 ? (a - 1) % 3 : 0;
    top = line == 0 ? 0 : line == 1 ? L.height / 2 : L.height;
  }
  const double x0 = col == 0 ? 0 : col == 1 ? -W / 2 : -W;
  auto rule = [&](P2 a, P2 b, const Look& k) { L.rules.push_back({a, b, k.color, k.trueColor}); };
  for (std::size_t i = 0; i < rows.size(); ++i) {
    Row& r = rows[i];
    const Para& p = text.paras[r.para];
    TextLayout::Line l;
    const double y = top + ys[i], own = indent(p, r.first), room = W - p.right - r.w;
    double at = x0, wider = 0;
    const char side = p.align ? p.align : col == 0 ? 'l' : col == 1 ? 'c' : 'r';
    if (side == 'c') at += room / 2;
    else if (side == 'r') at += room;
    else if ((side == 'd' || (side == 'j' && !r.last)) && r.spaces && room > 0) wider = room / r.spaces;
    l.s = r.s, l.x = at + own, l.y = y, l.w = r.w - own + wider * r.spaces;
    for (auto& q : r.set) {
      const Look& k = q.p->look;
      const double x = at + q.x + wider * double(q.space), slope = std::tan(k.oblique);
      auto run = [&](const std::u32string& s, double x, double y, double size) {
        if (s.empty()) return;
        TextLayout::Run o;
        o.s = s, o.x = x, o.y = y, o.w = across(s, k, size, true), o.font = k.font, o.height = size, o.wide = size * k.width, o.lean = slope * size, o.spread = k.spread, o.color = k.color, o.trueColor = k.trueColor;
        l.runs.push_back(std::move(o));
      };
      const double h = k.height, hs = h * kStack;
      if (!q.p->bar) run(q.p->a, x, y, h);
      else {
        const double wa = across(q.p->a, k, hs, true), wb = across(q.p->b, k, hs, true), w = q.w - h * 0.1;
        if (q.p->bar == '#') {
          run(q.p->a, x, y + h * 0.4, hs);
          run(q.p->b, x + wa + h * 0.5, y - h * 0.05, hs);
          rule({x + wa + h * 0.1, y - h * 0.1}, {x + wa + h * 0.4, y + h * 1.1}, k);
        } else if (q.p->bar == '^') {
          run(q.p->a, x, y + (k.stack == 0 ? hs + h * 0.1 : k.stack == 2 ? h - hs : h * 0.55), hs);
          run(q.p->b, x, y + (k.stack == 0 ? 0 : k.stack == 2 ? h - 2 * hs - h * 0.1 : h * 0.45 - hs), hs);
        } else {
          const double bar = h * 0.45;
          run(q.p->a, x + (w - wa) / 2, y + bar + h * 0.12, hs);
          run(q.p->b, x + (w - wb) / 2, y + bar - h * 0.12 - hs, hs);
          rule({x, y + bar}, {x + w, y + bar}, k);
        }
      }
      // A line under words goes on through the spaces between them.
      const Set* next = &q == &r.set.back() ? nullptr : &q + 1;
      auto joined = [&](bool Look::* f) { return k.*f ? next && next->p->look.*f ? at + next->x + wider * double(next->space) : x + q.w : x; };
      if (k.under) rule({x, y - h * 0.2}, {joined(&Look::under), y - h * 0.2}, k);
      if (k.over) rule({x, y + h * 1.2}, {joined(&Look::over), y + h * 1.2}, k);
      if (k.through) rule({x, y + h * 0.45}, {joined(&Look::through), y + h * 0.45}, k);
    }
    L.box.add(P2{l.x, l.y - r.tall * 0.2});
    L.box.add(P2{l.x + std::max(l.w, r.tall * 0.1), l.y + r.tall});
    L.lines.push_back(std::move(l));
  }
}
}  // namespace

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
  L.place = Xform::move(e.p()) * Xform::rotate({}, e.rotation);
  if (!e.raw.empty() && (e.type == EType::Text || e.type == EType::MText) && plainText(e.raw, e.type != EType::Text) == e.text) {
    layoutRich(L, e, e.raw);
    return L;
  }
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
    if (l.s.empty()) continue;
    TextLayout::Run r;
    r.s = l.s, r.x = l.x, r.y = l.y, r.w = l.w, r.font = L.font, r.height = L.height, r.wide = k, r.lean = std::tan(L.oblique) * L.height;
    l.runs.push_back(std::move(r));
  }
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
