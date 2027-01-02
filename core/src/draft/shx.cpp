// See shx.hpp for where the method comes from.
#include <akriti/draft/shx.hpp>
#include <akriti/draft/geom2d.hpp>

#include <mutex>
#include <algorithm>
#include <cmath>

namespace ak::draft {

namespace {
constexpr std::string_view kShapes10 = "AutoCAD-86 shapes 1.0\r\n\x1a", kShapes11 = "AutoCAD-86 shapes 1.1\r\n\x1a", kBig = "AutoCAD-86 bigfont 1.0\r\n\x1a",
                           kUnicode = "AutoCAD-86 unifont 1.0\r\n\x1a";
constexpr std::size_t kMaxFile = 32u << 20, kMaxName = 1024;
constexpr double kFar = 1e7;

// Every number comes from the file, so each step is checked against its length.
struct Bytes {
  const std::string& b;
  std::size_t at;
  bool ok = true;
  bool has(std::size_t n) const { return at <= b.size() && n <= b.size() - at; }
  unsigned byte() { if (!has(1)) { ok = false; return 0; } return (unsigned char)b[at++]; }
  unsigned u16() { const unsigned l = byte(), h = byte(); return l | h << 8; }
  std::uint32_t u32() { const std::uint32_t l = u16(), h = u16(); return l | h << 16; }
};
}  // namespace

bool ShxFile::record(std::uint16_t number, std::size_t at, std::size_t end) {
  // A name that ends in 0, then the pen program. Shape 0 tells about the font.
  std::size_t nul = at;
  while (nul < end && nul - at <= kMaxName && data_[nul] != 0) ++nul;
  if (nul >= end || data_[nul] != 0) return false;
  if (number == 0) { if (!headed_) header(nul + 1, end); }
  else records_.try_emplace(number, Record{nul + 1, end});
  return true;
}

void ShxFile::header(std::size_t at, std::size_t end) {
  headed_ = true;
  auto q = [&](std::size_t i) { return at + i < end ? (unsigned char)data_[at + i] : 0u; };
  above_ = q(0);
  dual_ = q(2) == 2;
  if (kind_ == Kind::Unicode) encoding_ = int(q(3));
  if (kind_ == Kind::BigFont && end - at >= 5 && q(1) == 0) width_ = q(3);
}

std::unique_ptr<ShxFile> ShxFile::parse(std::string bytes) {
  if (bytes.size() > kMaxFile) return nullptr;
  auto f = std::make_unique<ShxFile>();
  f->data_ = std::move(bytes);
  const std::string& d = f->data_;
  auto is = [&](std::string_view s) { return d.compare(0, s.size(), s) == 0; };
  if (is(kShapes10) || is(kShapes11)) {
    Bytes r{d, kShapes10.size()};
    r.u16(), r.u16();
    const std::size_t n = r.u16();
    if (!r.ok || !r.has(n * 4)) return nullptr;
    std::size_t at = r.at + n * 4;
    for (std::size_t i = 0; i < n; ++i) {
      const unsigned number = r.u16();
      const std::size_t len = r.u16();
      if (len > d.size() - at) break;
      f->record(std::uint16_t(number), at, at + len);
      at += len;
    }
  } else if (is(kBig)) {
    f->kind_ = Kind::BigFont;
    Bytes r{d, kBig.size()};
    const std::size_t other = r.u16(), count = r.u16(), ranges = r.u16();
    if (!r.ok || ranges > 256 || !r.has(ranges * 4)) return nullptr;
    r.at += ranges * 4;
    const std::size_t n = r.has(count * 8) ? count : other;
    if (!r.has(n * 8)) return nullptr;
    for (std::size_t i = 0; i < n; ++i) {
      const unsigned number = r.u16();
      const std::size_t len = r.u16(), at = r.u32();
      if (len && at < d.size() && len <= d.size() - at) f->record(std::uint16_t(number), at, at + len);
    }
  } else if (is(kUnicode)) {
    f->kind_ = Kind::Unicode;
    Bytes r{d, kUnicode.size()};
    const std::uint32_t count = r.u32();
    const std::size_t info = r.u16();
    if (!r.ok || !r.has(info)) return nullptr;
    const std::size_t end = r.at + info;
    std::size_t nul = r.at;
    while (nul < end && d[nul] != 0) ++nul;
    f->header(std::min(nul + 1, end), end);
    r.at = end;
    for (std::uint32_t i = 1; i < count; ++i) {
      const unsigned number = r.u16();
      const std::size_t len = r.u16();
      if (!r.ok || !r.has(len)) break;
      f->record(std::uint16_t(number), r.at, r.at + len);
      r.at += len;
    }
  } else return nullptr;
  if (f->records_.empty()) return nullptr;
  if (f->width_ <= 0) f->width_ = f->above_;
  return f;
}

// ---- the pen program ------------------------------------------------------------------------------------------
// A byte with a length in its high half is a line in one of 16 directions. 0 ends, 1 and 2 put the pen down and
// up, 3 and 4 divide and multiply lengths, 5 and 6 keep and take back the place, 7 draws another shape, 8 and 9 are
// steps in x and y, 10 to 13 arcs, 14 says that what follows is for writing downwards only.
struct ShxPen {
  const ShxFile& f;
  int turn;
  P2 at{}, axes{1, 1};
  double scale = 1;
  bool down = true;
  std::vector<P2> stack, now;
  std::vector<std::vector<P2>> out;
  int steps = 0, points = 0;

  void lift() { if (now.size() > 1) out.push_back(std::move(now)); now.clear(); }
  bool to(P2 p) {
    if (!(std::fabs(p.x) <= kFar && std::fabs(p.y) <= kFar)) return false;
    if (down) {
      if (now.empty()) now.push_back(at);
      now.push_back(p);
      if (++points > 8192) return false;
    } else lift();
    at = p;
    return true;
  }
  bool by(P2 d) { return to({at.x + d.x * scale * axes.x, at.y + d.y * scale * axes.y}); }
  bool arc(double radius, double from, double sweep) {
    const double r = radius * scale;
    if (!(r > 0) || !std::isfinite(r) || !std::isfinite(sweep)) return true;
    const int n = down ? std::clamp(int(std::ceil(std::fabs(sweep) / (2 * kPi) * turn)), 1, turn) : 1;
    const P2 start = at;
    for (int i = 1; i <= n; ++i) {
      const double a = from + sweep * i / n;
      if (!to({start.x + (std::cos(a) - std::cos(from)) * r * axes.x, start.y + (std::sin(a) - std::sin(from)) * r * axes.y})) return false;
    }
    return true;
  }
  bool bulge(P2 d, double q) {
    const double b = std::clamp(q, -127.0, 127.0) / 127;
    if (b == 0 || !down || (d.x == 0 && d.y == 0)) return by(d);
    const double k = (1 - b * b) / (4 * b);
    const P2 c{d.x / 2 - d.y * k, d.y / 2 + d.x * k};      // the middle, from where the pen is
    return arc(std::hypot(c.x, c.y), std::atan2(-c.y, -c.x), 4 * std::atan(b));
  }

  bool run(std::uint16_t number, int depth) {
    if (depth >= 16) return false;
    auto it = f.records_.find(number);
    if (it == f.records_.end()) return false;
    std::size_t p = it->second.at;
    const std::size_t end = it->second.end;
    bool ok = true, skip = false;
    auto byte = [&]() -> unsigned { if (p >= end) { ok = false; return 0; } return (unsigned char)f.data_[p++]; };
    auto signedByte = [&] { return double((signed char)byte()); };
    while (p < end) {
      if (++steps > 32768) return false;
      const unsigned c = byte();
      const bool go = !skip;
      skip = false;
      switch (c) {
        case 0: return true;
        case 1: if (go) down = true; break;
        case 2: if (go) down = false, lift(); break;
        case 3: case 4: {
          const double k = byte();
          if (!ok) return false;
          if (go && k > 0) { scale = c == 3 ? scale / k : scale * k; if (!(scale >= 1e-9 && scale <= kFar)) return false; }
          break;
        }
        case 5: if (go) { if (stack.size() >= 64) return false; stack.push_back(at); } break;
        case 6: if (go) { lift(); if (!stack.empty()) at = stack.back(), stack.pop_back(); } break;
        case 7: {
          if (f.kind_ == ShxFile::Kind::Unicode) { const unsigned h = byte(), l = byte(); if (!ok || (go && !run(std::uint16_t(h << 8 | l), depth + 1))) return false; break; }
          const unsigned n = byte();
          if (!ok) return false;
          if (f.kind_ == ShxFile::Kind::Shapes || n) { if (go && !run(std::uint16_t(n), depth + 1)) return false; break; }
          // In the large fonts of the Far East: a part drawn in a box of the letter's cell.
          const unsigned h = byte(), l = byte();
          const double x = byte(), y = byte(), w = byte(), t = byte();
          if (!ok) return false;
          if (!go) break;
          const P2 was = at, had = axes;
          const bool pen = down;
          const double cy = f.above_ > 0 ? f.above_ : 1, cx = f.width_ > 0 ? f.width_ : cy;
          lift();
          at = {at.x + x * axes.x * scale, at.y + y * axes.y * scale};
          axes = {axes.x * w / cx, axes.y * t / cy};
          const bool good = run(std::uint16_t(h << 8 | l), depth + 1);
          lift();
          axes = had, at = was, down = pen;
          if (!good) return false;
          break;
        }
        case 8: case 9: case 12: case 13:
          for (;;) {
            if (++steps > 32768) return false;
            const double x = signedByte(), y = signedByte();
            if (!ok) return false;
            if ((c == 9 || c == 13) && x == 0 && y == 0) break;
            const double b = c >= 12 ? signedByte() : 0;
            if (!ok || (go && !bulge({x, y}, b))) return false;
            if (c == 8 || c == 12) break;
          }
          break;
        case 10: case 11: {
          double a0 = 0, a1 = 1, r;
          if (c == 11) { a0 = byte() / 256.0; const unsigned q = byte(); a1 = q ? q / 256.0 : 1; const unsigned h = byte(); r = h << 8 | byte(); }
          else r = byte();
          const unsigned s = byte();
          if (!ok) return false;
          const double sign = s & 0x80 ? -1 : 1, first = s >> 4 & 7, n = s & 7 ? s & 7 : 8, k = kPi / 4;
          if (go && !(c == 10 ? arc(r, first * k, sign * n * k) : arc(r, (first + sign * a0) * k, sign * (n - 1 + a1 - a0) * k))) return false;
          break;
        }
        case 14: skip = f.dual_ && go; break;
        case 15: break;
        default: {
          static const P2 way[16] = {{1, 0}, {1, .5}, {1, 1}, {.5, 1}, {0, 1}, {-.5, 1}, {-1, 1}, {-1, .5}, {-1, 0}, {-1, -.5}, {-1, -1}, {-.5, -1}, {0, -1}, {.5, -1}, {1, -1}, {1, -.5}};
          if (go && !by(way[c & 15] * double(c >> 4))) return false;
        }
      }
    }
    return true;
  }
};

bool ShxFile::draw(std::uint16_t number, int steps, Glyph& out) const {
  ShxPen p{*this, std::max(steps, 4)};
  if (!p.run(number, 0)) return false;
  p.lift();
  out.strokes = std::move(p.out);
  out.advance = p.at;
  return true;
}

std::uint16_t ShxFile::shapeOf(char32_t c) const {
  auto first = [&](std::initializer_list<char32_t> l) -> std::uint16_t { for (char32_t q : l) if (q && q < 0x10000 && has(std::uint16_t(q))) return std::uint16_t(q); return 0; };
  const bool unicode = kind_ == Kind::Unicode && encoding_ == 0;
  if (c == 0xD8 || c == 0x2300) c = 0x2205;                // Design Studio writes %%c as Ø
  // %%d %%p %%c: shapes 256 to 258, or where other fonts keep them.
  if (c == 0xB0) return unicode ? first({0xB0, 256, 127}) : first({256, 0xB0, 127});
  if (c == 0xB1) return unicode ? first({0xB1, 257, 128}) : first({257, 0xB1, 128});
  if (c == 0x2205) return unicode ? first({0x2205, 0x2300, 258, 129, 0xD8}) : first({258, 129, 0xD8});
  if (unicode || c < 0x80 || (c >= 0xA0 && c < 0x100)) return first({c});
  // The letters Windows keeps between 128 and 159.
  static const char32_t high[] = {0x20AC, 0, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17D, 0,
                                  0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0, 0x17E, 0x178};
  for (char32_t i = 1; i < 32; ++i) if (high[i] == c) return first({0x80 + i});
  return 0;
}

namespace {
class ShxLetters : public Font {
 public:
  explicit ShxLetters(std::unique_ptr<ShxFile> f) : file_(std::move(f)) {}
  double advance(char32_t c) const override { return letter(c, 0).adv; }
  bool stroke() const override { return true; }
  const std::vector<std::vector<P2>>& strokes(char32_t c, int d) const override { return letter(c, std::clamp(d, 0, 2)).paths; }
  const std::vector<std::array<P2, 4>>& fill(char32_t, int) const override { static const std::vector<std::array<P2, 4>> none; return none; }

 private:
  struct Letter { std::vector<std::vector<P2>> paths; double adv = 0; };
  const Letter& letter(char32_t c, int d) const {
    if (c == '\t' || c == 0xA0) c = ' ';
    const std::lock_guard<std::mutex> lock(lock_);   // what is in the map stays where it is
    auto [it, fresh] = cache_[d].try_emplace(c);
    Letter& l = it->second;
    if (!fresh) return l;
    ShxFile::Glyph g;
    std::uint16_t n = file_->shapeOf(c);
    if (!n && c == 0x2019) n = file_->shapeOf('\'');
    if (!n && c >= 0x2010 && c <= 0x2015) n = file_->shapeOf('-');
    if (n && file_->draw(n, d == 0 ? 8 : d == 1 ? 16 : 48, g)) {
      const double k = 1 / file_->above();
      l.adv = g.advance.x * k;
      l.paths = std::move(g.strokes);
      for (auto& s : l.paths) for (auto& p : s) p = p * k;
    } else {                                               // a letter that the font lacks
      l.paths = strokeFont().strokes(c, d);
      l.adv = strokeFont().advance(c);
    }
    return l;
  }
  std::unique_ptr<ShxFile> file_;
  mutable std::mutex lock_;
  mutable std::unordered_map<char32_t, Letter> cache_[3];
};
}  // namespace

std::unique_ptr<Font> shxFont(std::string bytes) {
  auto f = ShxFile::parse(std::move(bytes));
  if (!f || f->above() <= 0 || f->kind() == ShxFile::Kind::BigFont) return nullptr;
  if (!f->has('A') && !f->has('a') && !f->has('0')) return nullptr;     // symbols, not letters
  return std::make_unique<ShxLetters>(std::move(f));
}

}  // namespace ak::draft
