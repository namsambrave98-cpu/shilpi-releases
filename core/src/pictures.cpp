#include <akriti/pictures.hpp>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <sstream>
#include <stdexcept>

namespace ak::pictures {

namespace {

using Bytes = const std::string&;
constexpr std::size_t kMost = std::size_t(1) << 28;   // pixels: more is a damaged header

struct Bad : std::runtime_error {
  using std::runtime_error::runtime_error;
};

std::uint8_t byteOf(double v) { return std::uint8_t(std::lround(std::clamp(v, 0.0, 255.0))); }
std::uint8_t shown(float v) { return byteOf(std::pow(std::clamp(double(v), 0.0, 1.0), 1 / 2.2) * 255); }
void check(std::int64_t w, std::int64_t h) {
  if (w < 1 || h < 1 || w > 65536 || h > 65536 || std::size_t(w) * std::size_t(h) > kMost) throw Bad("its size makes no sense");
}
std::string inflate(const char* p, std::size_t n, std::size_t most) {
  std::string out(most, '\0');
  const int got = stbi_zlib_decode_buffer(out.data(), int(most), p, int(n));
  if (got < 0) throw Bad("it is damaged");
  out.resize(std::size_t(got));
  return out;
}

// Reads numbers of either byte order, never past the end.
struct In {
  Bytes b;
  bool big = false;
  std::uint8_t at(std::size_t i) const {
    if (i >= b.size()) throw Bad("it ends too soon");
    return std::uint8_t(b[i]);
  }
  std::uint32_t u16(std::size_t i) const { return big ? std::uint32_t(at(i)) << 8 | at(i + 1) : std::uint32_t(at(i + 1)) << 8 | at(i); }
  std::uint32_t u32(std::size_t i) const { return big ? u16(i) << 16 | u16(i + 2) : u16(i + 2) << 16 | u16(i); }
  std::uint64_t u64(std::size_t i) const { return std::uint64_t(u32(i + 4)) << 32 | u32(i); }
};

float half(std::uint32_t h) {
  const std::uint32_t s = h >> 15 & 1, e = h >> 10 & 31, m = h & 1023;
  const float v = e == 0 ? std::ldexp(float(m), -24) : e == 31 ? (m ? 0.f : 65504.f) : std::ldexp(float(m + 1024), int(e) - 25);
  return s ? -v : v;
}

// ---- TIFF -------------------------------------------------------------------------------------------

std::string unpackBits(const char* p, std::size_t n, std::size_t most) {
  std::string out;
  for (std::size_t i = 0; i < n && out.size() < most;) {
    const int c = std::int8_t(p[i++]);
    if (c >= 0) {
      const std::size_t k = std::min<std::size_t>(std::size_t(c) + 1, n - i);
      out.append(p + i, k), i += k;
    } else if (c != -128 && i < n) {
      out.append(std::size_t(1 - c), p[i++]);
    }
  }
  return out;
}

std::string lzw(const char* p, std::size_t n, std::size_t most) {
  std::string out;
  struct Entry { int before; std::uint8_t last, first; int len; };
  std::vector<Entry> t;
  auto reset = [&] {
    t.clear();
    for (int i = 0; i < 258; ++i) t.push_back({-1, std::uint8_t(i), std::uint8_t(i), 1});
  };
  reset();
  std::uint32_t acc = 0;
  int have = 0, bits = 9, old = -1;
  std::size_t i = 0;
  while (out.size() < most) {
    while (have < bits && i < n) acc = acc << 8 | std::uint8_t(p[i++]), have += 8;
    if (have < bits) break;
    const int code = int(acc >> (have - bits) & ((1u << bits) - 1));
    have -= bits;
    if (code == 257) break;
    if (code == 256) {
      reset(), bits = 9, old = -1;
      continue;
    }
    if (code > int(t.size()) || (code == int(t.size()) && old < 0)) throw Bad("it is damaged");
    const bool next = code == int(t.size());
    const Entry e = t[std::size_t(next ? old : code)];
    const std::size_t from = out.size();
    out.resize(from + std::size_t(e.len));
    for (int k = next ? old : code, q = e.len - 1; k >= 0 && q >= 0; k = t[std::size_t(k)].before, --q) out[from + std::size_t(q)] = char(t[std::size_t(k)].last);
    if (next) out += char(e.first);
    if (old >= 0 && t.size() < 4096) {
      const Entry& w = t[std::size_t(old)];
      t.push_back({old, e.first, w.first, w.len + 1});
    }
    old = code;
    // TIFF moves to longer codes one entry early.
    bits = t.size() >= 2047 ? 12 : t.size() >= 1023 ? 11 : t.size() >= 511 ? 10 : 9;
  }
  return out;
}

Picture tiff(Bytes b) {
  In in{b, b[0] == 'M'};
  if (in.u16(2) != 42) throw Bad("it is a BigTIFF, which is not read");
  std::size_t dir = in.u32(4);
  std::map<std::uint32_t, std::vector<double>> tag;
  const std::uint32_t n = in.u16(dir);
  for (std::uint32_t k = 0; k < n; ++k) {
    const std::size_t e = dir + 2 + k * 12;
    const std::uint32_t id = in.u16(e), type = in.u16(e + 2), count = in.u32(e + 4);
    const int len = type == 1 || type == 2 || type == 6 || type == 7 ? 1 : type == 3 || type == 8 ? 2 : type == 4 || type == 9 || type == 11 ? 4 : type == 5 || type == 10 || type == 12 ? 8 : 0;
    if (!len || count > 1u << 24) continue;
    if (id > 340 || id == 270 || id == 305 || id == 306) continue;
    const std::size_t at = std::size_t(len) * count <= 4 ? e + 8 : in.u32(e + 8);
    auto& v = tag[id];
    for (std::uint32_t i = 0; i < count; ++i) {
      const std::size_t p = at + std::size_t(len) * i;
      v.push_back(len == 1 ? in.at(p) : len == 2 ? in.u16(p) : len == 4 ? in.u32(p) : type == 5 && in.u32(p + 4) ? double(in.u32(p)) / in.u32(p + 4) : 0);
    }
  }
  auto one = [&](std::uint32_t id, double def) { return tag.count(id) && !tag[id].empty() ? tag[id][0] : def; };
  const std::int64_t W = std::int64_t(one(256, 0)), H = std::int64_t(one(257, 0));
  check(W, H);
  const int bits = int(one(258, 1)), pack = int(one(259, 1)), kind = int(one(262, 1)), per = std::max(1, int(one(277, 1)));
  const int predictor = int(one(317, 1)), format = int(one(339, 1));
  const bool planes = one(284, 1) == 2 && per > 1;
  if (pack == 6 || pack == 7) throw Bad("it is a TIFF with JPEG inside, which is not read");
  if (pack != 1 && pack != 5 && pack != 8 && pack != 32946 && pack != 32773) throw Bad("it is a kind of TIFF that is not read (compression " + std::to_string(pack) + ")");
  if (kind > 3 && kind != 5) throw Bad("it is a kind of TIFF that is not read (colours " + std::to_string(kind) + ")");
  if (per > 8 || !(bits == 1 || bits == 4 || bits == 8 || bits == 16 || bits == 32)) throw Bad("it is a kind of TIFF that is not read (" + std::to_string(bits) + " bits)");
  const bool tiles = tag.count(322) > 0;
  const std::int64_t bw = tiles ? std::int64_t(one(322, 0)) : W, bh = tiles ? std::int64_t(one(323, 0)) : std::min<std::int64_t>(H, std::int64_t(one(278, double(H))));
  check(bw, bh);
  const auto &where = tag[tiles ? 324u : 273u], &sizes = tag[tiles ? 325u : 279u];
  const std::int64_t across = (W + bw - 1) / bw, down = (H + bh - 1) / bh;
  const int here = planes ? 1 : per;
  std::vector<float> val(std::size_t(W) * std::size_t(H) * std::size_t(per), 0.f);
  const std::size_t line = std::size_t((bw * here * bits + 7) / 8);
  for (int pl = 0; pl < (planes ? per : 1); ++pl)
    for (std::int64_t q = 0; q < across * down; ++q) {
      const std::size_t k = std::size_t(pl) * std::size_t(across * down) + std::size_t(q);
      if (k >= where.size()) break;
      const std::size_t from = std::size_t(where[k]), len = std::min(k < sizes.size() ? std::size_t(sizes[k]) : b.size(), b.size() - std::min(b.size(), from));
      const std::size_t most = line * std::size_t(bh);
      std::string raw = pack == 1 ? b.substr(std::min(from, b.size()), std::min(len, most)) : pack == 5 ? lzw(b.data() + from, len, most) : pack == 32773 ? unpackBits(b.data() + from, len, most) : inflate(b.data() + from, len, most);
      raw.resize(most, '\0');
      for (std::int64_t y = 0; y < bh; ++y) {
        const std::int64_t gy = q / across * bh + y;
        if (gy >= H) break;
        std::uint8_t* r = reinterpret_cast<std::uint8_t*>(raw.data()) + line * std::size_t(y);
        if (predictor == 3 && bits >= 16) {   // floating point: bytes apart, highest first
          const std::size_t each = std::size_t(bits / 8), cnt = std::size_t(bw) * std::size_t(here);
          for (std::size_t i = std::size_t(here); i < line; ++i) r[i] = std::uint8_t(r[i] + r[i - std::size_t(here)]);
          std::string tmp(reinterpret_cast<char*>(r), line);
          for (std::size_t i = 0; i < cnt; ++i)
            for (std::size_t c = 0; c < each; ++c) r[i * each + (in.big ? c : each - 1 - c)] = std::uint8_t(tmp[c * cnt + i]);
        } else if (predictor == 2 && bits == 8) {
          for (std::size_t i = std::size_t(here); i < line; ++i) r[i] = std::uint8_t(r[i] + r[i - std::size_t(here)]);
        } else if (predictor == 2 && bits == 16) {
          for (std::size_t i = std::size_t(here); i < line / 2; ++i) {
            auto get = [&](std::size_t j) { return in.big ? r[j * 2] << 8 | r[j * 2 + 1] : r[j * 2 + 1] << 8 | r[j * 2]; };
            const int v = (get(i) + get(i - std::size_t(here))) & 0xffff;
            r[i * 2] = std::uint8_t(in.big ? v >> 8 : v), r[i * 2 + 1] = std::uint8_t(in.big ? v : v >> 8);
          }
        }
        for (std::int64_t x = 0; x < bw; ++x) {
          const std::int64_t gx = q % across * bw + x;
          if (gx >= W) break;
          for (int c = 0; c < here; ++c) {
            const std::size_t i = std::size_t(x * here + c);
            float v = 0;
            if (bits == 8) v = kind == 3 ? float(r[i]) : r[i] / 255.f;
            else if (bits == 16) {
              const std::uint32_t u = in.big ? std::uint32_t(r[i * 2]) << 8 | r[i * 2 + 1] : std::uint32_t(r[i * 2 + 1]) << 8 | r[i * 2];
              v = format == 3 ? half(u) : u / 65535.f;
            } else if (bits == 32) {
              std::uint32_t u = in.big ? std::uint32_t(r[i * 4]) << 24 | std::uint32_t(r[i * 4 + 1]) << 16 | std::uint32_t(r[i * 4 + 2]) << 8 | r[i * 4 + 3]
                                       : std::uint32_t(r[i * 4 + 3]) << 24 | std::uint32_t(r[i * 4 + 2]) << 16 | std::uint32_t(r[i * 4 + 1]) << 8 | r[i * 4];
              if (format == 3) std::memcpy(&v, &u, 4);
              else v = float(u / 4294967295.0);
            } else {
              const int u = bits == 1 ? r[i / 8] >> (7 - i % 8) & 1 : i % 2 ? r[i / 2] & 15 : r[i / 2] >> 4;
              v = kind == 3 ? float(u) : u / float((1 << bits) - 1);
            }
            val[(std::size_t(gy) * std::size_t(W) + std::size_t(gx)) * std::size_t(per) + std::size_t(planes ? pl : c)] = v;
          }
        }
      }
    }
  Picture p;
  p.width = int(W), p.height = int(H);
  p.rgba.resize(std::size_t(W) * std::size_t(H) * 4, 255);
  const auto& map = tag[320];
  const std::size_t entries = map.size() / 3;
  const bool light = format == 3;
  if (light) p.light.resize(std::size_t(W) * std::size_t(H) * 3);
  const int colours = kind == 2 ? 3 : kind == 5 ? 4 : 1;
  for (std::size_t i = 0; i < std::size_t(W) * std::size_t(H); ++i) {
    const float* v = &val[i * std::size_t(per)];
    float c[3] = {v[0], v[0], v[0]};
    if (kind == 2 && per >= 3) c[1] = v[1], c[2] = v[2];
    if (kind == 0) c[0] = c[1] = c[2] = 1 - v[0];
    if (kind == 5 && per >= 4)
      for (int k = 0; k < 3; ++k) c[k] = (1 - v[k]) * (1 - v[3]);
    if (kind == 3)
      for (std::size_t k = 0; k < 3; ++k) c[k] = std::size_t(v[0]) < entries ? float(map[k * entries + std::size_t(v[0])] / 65535) : 0;
    for (int k = 0; k < 3; ++k) {
      p.rgba[i * 4 + std::size_t(k)] = light ? shown(c[k]) : byteOf(double(c[k]) * 255);
      if (light) p.light[i * 3 + std::size_t(k)] = c[k];
    }
    if (per > colours && kind != 3) p.rgba[i * 4 + 3] = byteOf(double(v[colours]) * 255);
  }
  return p;
}

// ---- DDS --------------------------------------------------------------------------------------------

Picture dds(Bytes b) {
  In in{b};
  const std::int64_t H = in.u32(12), W = in.u32(16);
  check(W, H);
  const std::uint32_t flags = in.u32(80), bits = in.u32(88);
  std::string four = b.substr(84, 4);
  std::size_t at = 128;
  bool srgbOrder = false;
  if (four == "DX10") {
    const std::uint32_t f = in.u32(128);
    at = 148;
    four = f >= 70 && f <= 72 ? "DXT1" : f >= 73 && f <= 75 ? "DXT3" : f >= 76 && f <= 78 ? "DXT5" : f >= 79 && f <= 81 ? "ATI1" : f >= 82 && f <= 84 ? "ATI2" : f == 28 || f == 29 ? "RGBA" : f == 87 || f == 91 ? "BGRA" : "";
    if (four.empty()) throw Bad("it is a kind of DDS that is not read (format " + std::to_string(f) + ")");
    srgbOrder = four == "RGBA" || four == "BGRA";
  }
  Picture p;
  p.width = int(W), p.height = int(H);
  p.rgba.assign(std::size_t(W) * std::size_t(H) * 4, 255);
  auto put = [&](std::int64_t x, std::int64_t y, int r, int g, int bl, int a) {
    if (x >= W || y >= H) return;
    auto* q = &p.rgba[std::size_t(y * W + x) * 4];
    q[0] = std::uint8_t(r), q[1] = std::uint8_t(g), q[2] = std::uint8_t(bl), q[3] = std::uint8_t(a);
  };
  if (srgbOrder || !(flags & 4)) {
    std::uint32_t mask[4] = {srgbOrder ? (four == "RGBA" ? 0xffu : 0xff0000u) : in.u32(92), srgbOrder ? 0xff00u : in.u32(96), srgbOrder ? (four == "RGBA" ? 0xff0000u : 0xffu) : in.u32(100), srgbOrder ? 0xff000000u : (flags & 3) ? in.u32(104) : 0u};
    const std::size_t each = srgbOrder ? 4 : bits / 8;
    if (each < 1 || each > 4) throw Bad("it is a kind of DDS that is not read");
    const bool grey = (flags & 0x20000) && !srgbOrder;
    for (std::int64_t y = 0; y < H; ++y)
      for (std::int64_t x = 0; x < W; ++x, at += each) {
        std::uint32_t v = 0;
        for (std::size_t k = 0; k < each; ++k) v |= std::uint32_t(in.at(at + k)) << (8 * k);
        int c[4];
        for (int k = 0; k < 4; ++k) {
          if (!mask[k]) { c[k] = k == 3 ? 255 : 0; continue; }
          int low = 0;
          while (!(mask[k] >> low & 1)) ++low;
          c[k] = int(double(v & mask[k]) / mask[k] * 255 + 0.5);
          (void)low;
        }
        if (grey) c[1] = c[2] = c[0];
        put(x, y, c[0], c[1], c[2], c[3]);
      }
    return p;
  }
  const int mode = four == "DXT1" ? 1 : four == "DXT2" || four == "DXT3" ? 3 : four == "DXT4" || four == "DXT5" ? 5 : four == "ATI1" || four == "BC4U" ? 4 : four == "ATI2" || four == "BC5U" ? 2 : 0;
  if (!mode) throw Bad("it is a kind of DDS that is not read (" + four + ")");
  auto ramp = [&](std::size_t from, int out[16]) {   // a block of single values
    int v[8] = {in.at(from), in.at(from + 1)};
    for (int k = 2; k < 8; ++k) v[k] = v[0] > v[1] ? ((8 - k) * v[0] + (k - 1) * v[1]) / 7 : k < 6 ? ((6 - k) * v[0] + (k - 1) * v[1]) / 5 : k == 6 ? 0 : 255;
    std::uint64_t t = 0;
    for (int k = 0; k < 6; ++k) t |= std::uint64_t(in.at(from + 2 + std::size_t(k))) << (8 * k);
    for (int k = 0; k < 16; ++k) out[k] = v[t >> (3 * k) & 7];
  };
  for (std::int64_t by = 0; by < (H + 3) / 4; ++by)
    for (std::int64_t bx = 0; bx < (W + 3) / 4; ++bx) {
      int a[16], g2[16];
      std::fill(a, a + 16, 255);
      if (mode == 4) ramp(at, a), at += 8;
      if (mode == 2) ramp(at, a), ramp(at + 8, g2), at += 16;
      if (mode == 4 || mode == 2) {
        for (int k = 0; k < 16; ++k) {
          if (mode == 4) { put(bx * 4 + k % 4, by * 4 + k / 4, a[k], a[k], a[k], 255); continue; }
          // Two channels: a normal map whose third is worked out.
          const double x = a[k] / 127.5 - 1, y = g2[k] / 127.5 - 1, z = std::sqrt(std::max(0.0, 1 - x * x - y * y));
          put(bx * 4 + k % 4, by * 4 + k / 4, a[k], g2[k], byteOf((z + 1) * 127.5), 255);
        }
        continue;
      }
      if (mode == 3) {
        for (int k = 0; k < 16; ++k) a[k] = (in.at(at + std::size_t(k / 2)) >> (k % 2 * 4) & 15) * 17;
        at += 8;
      } else if (mode == 5) {
        ramp(at, a), at += 8;
      }
      const std::uint32_t c0 = in.u16(at), c1 = in.u16(at + 2), idx = in.u32(at + 4);
      at += 8;
      int c[4][3];
      auto open = [](std::uint32_t v, int* o) { o[0] = int(v >> 11 & 31) * 255 / 31, o[1] = int(v >> 5 & 63) * 255 / 63, o[2] = int(v & 31) * 255 / 31; };
      open(c0, c[0]), open(c1, c[1]);
      const bool cut = mode == 1 && c0 <= c1;
      for (int k = 0; k < 3; ++k) {
        c[2][k] = cut ? (c[0][k] + c[1][k]) / 2 : (2 * c[0][k] + c[1][k]) / 3;
        c[3][k] = cut ? 0 : (c[0][k] + 2 * c[1][k]) / 3;
      }
      for (int k = 0; k < 16; ++k) {
        const int i = int(idx >> (2 * k) & 3);
        put(bx * 4 + k % 4, by * 4 + k / 4, c[i][0], c[i][1], c[i][2], cut && i == 3 ? 0 : a[k]);
      }
    }
  return p;
}

// ---- OpenEXR ------------------------------------------------------------------------------------------

Picture exr(Bytes b) {
  In in{b};
  if (in.u32(4) & 0x1a00) throw Bad("it is a kind of EXR that is not read (tiles, depth or several parts)");
  std::size_t at = 8;
  auto word = [&] {
    std::string s;
    while (const char c = char(in.at(at++))) s += c;
    return s;
  };
  struct Channel { std::string name; int type; };
  std::vector<Channel> channels;
  int pack = 0;
  std::int64_t x0 = 0, y0 = 0, x1 = -1, y1 = -1;
  for (;;) {
    const std::string name = word();
    if (name.empty()) break;
    const std::string type = word();
    const std::size_t len = in.u32(at), from = at + 4;
    if (name == "channels") {
      at = from;
      for (;;) {
        const std::string c = word();
        if (c.empty()) break;
        channels.push_back({c, int(in.u32(at))});
        if (in.u32(at + 8) != 1 || in.u32(at + 12) != 1) throw Bad("it is a kind of EXR that is not read (thinned channels)");
        at += 16;
      }
    } else if (name == "compression") pack = in.at(from);
    else if (name == "dataWindow") x0 = std::int32_t(in.u32(from)), y0 = std::int32_t(in.u32(from + 4)), x1 = std::int32_t(in.u32(from + 8)), y1 = std::int32_t(in.u32(from + 12));
    at = from + len;
  }
  static const char* kNames[] = {"", "RLE", "ZIPS", "ZIP", "PIZ", "PXR24", "B44", "B44A", "DWAA", "DWAB"};
  if (pack > 3) throw Bad(std::string("it is an EXR packed with ") + (pack < 10 ? kNames[pack] : "something newer") + "; save it with ZIP instead");
  const std::int64_t W = x1 - x0 + 1, H = y1 - y0 + 1;
  check(W, H);
  std::size_t line = 0;
  for (auto& c : channels) line += std::size_t(W) * (c.type == 1 ? 2 : 4);
  const std::int64_t rows = pack == 3 ? 16 : 1, blocks = (H + rows - 1) / rows;
  std::vector<float> px(std::size_t(W) * std::size_t(H) * 4, 0.f);
  bool alpha = false, grey = false;
  for (auto& c : channels) alpha = alpha || c.name == "A", grey = grey || c.name == "Y";
  for (std::int64_t k = 0; k < blocks; ++k) {
    const std::size_t p = std::size_t(in.u64(at + std::size_t(k) * 8));
    const std::int64_t y = std::int32_t(in.u32(p)) - y0;
    const std::size_t len = in.u32(p + 4);
    if (y < 0 || y >= H || p + 8 + len > b.size()) throw Bad("it is damaged");
    const std::int64_t n = std::min(rows, H - y);
    const std::size_t want = line * std::size_t(n);
    std::string raw;
    if (pack == 0 || len >= want) raw = b.substr(p + 8, want);
    else {
      std::string t;
      if (pack == 1) {
        for (std::size_t i = p + 8; i < p + 8 + len && t.size() < want;) {
          const int c = std::int8_t(b[i++]);
          if (c < 0) t.append(b, i, std::size_t(-c)), i += std::size_t(-c);
          else t.append(std::size_t(c) + 1, char(in.at(i++)));
        }
      } else {
        t = inflate(b.data() + p + 8, len, want);
      }
      for (std::size_t i = 1; i < t.size(); ++i) t[i] = char(std::uint8_t(t[i - 1]) + std::uint8_t(t[i]) - 128);
      raw.resize(t.size());
      const std::size_t half1 = (t.size() + 1) / 2;
      for (std::size_t i = 0; i < t.size(); ++i) raw[i] = t[i % 2 ? half1 + i / 2 : i / 2];
    }
    if (raw.size() < want) throw Bad("it is damaged");
    In r{raw};
    std::size_t q = 0;
    for (std::int64_t j = 0; j < n; ++j)
      for (auto& c : channels) {
        const int to = c.name == "R" ? 0 : c.name == "G" ? 1 : c.name == "B" ? 2 : c.name == "A" ? 3 : c.name == "Y" ? 0 : -1;
        for (std::int64_t x = 0; x < W; ++x) {
          float v = 0;
          if (c.type == 1) v = half(r.u16(q)), q += 2;
          else {
            const std::uint32_t u = r.u32(q);
            q += 4;
            if (c.type == 2) std::memcpy(&v, &u, 4);
            else v = float(u);
          }
          if (to >= 0) px[(std::size_t(y + j) * std::size_t(W) + std::size_t(x)) * 4 + std::size_t(to)] = std::isfinite(v) ? v : 0;
        }
      }
  }
  Picture p;
  p.width = int(W), p.height = int(H);
  p.rgba.resize(px.size()), p.light.resize(px.size() / 4 * 3);
  for (std::size_t i = 0; i < px.size() / 4; ++i) {
    if (grey) px[i * 4 + 1] = px[i * 4 + 2] = px[i * 4];
    for (std::size_t c = 0; c < 3; ++c) p.light[i * 3 + c] = px[i * 4 + c], p.rgba[i * 4 + c] = shown(px[i * 4 + c]);
    p.rgba[i * 4 + 3] = alpha ? byteOf(px[i * 4 + 3] * 255) : 255;
  }
  return p;
}

enum class Kind { Other, Tiff, Dds, Exr, Hdr };
Kind kindOf(Bytes b) {
  if (b.size() > 8 && ((b[0] == 'I' && b[1] == 'I' && b[2] == 42) || (b[0] == 'M' && b[1] == 'M' && b[3] == 42) || (b[0] == 'I' && b[1] == 'I' && b[2] == 43))) return Kind::Tiff;
  if (b.size() > 128 && b.compare(0, 4, "DDS ") == 0) return Kind::Dds;
  if (b.size() > 8 && b.compare(0, 4, "\x76\x2f\x31\x01") == 0) return Kind::Exr;
  if (b.compare(0, 2, "#?") == 0) return Kind::Hdr;
  return Kind::Other;
}

}  // namespace

std::optional<Picture> decode(const std::string& b, std::string* why) {
  auto say = [&](const std::string& s) {
    if (why) *why = s;
  };
  try {
    switch (kindOf(b)) {
      case Kind::Tiff: return tiff(b);
      case Kind::Dds: return dds(b);
      case Kind::Exr: return exr(b);
      case Kind::Hdr: {
        int w = 0, h = 0, n = 0;
        float* px = stbi_loadf_from_memory(reinterpret_cast<const stbi_uc*>(b.data()), int(b.size()), &w, &h, &n, 3);
        if (!px) throw Bad("it is damaged");
        Picture p;
        p.width = w, p.height = h;
        p.light.assign(px, px + std::size_t(w) * std::size_t(h) * 3);
        stbi_image_free(px);
        p.rgba.resize(std::size_t(w) * std::size_t(h) * 4, 255);
        for (std::size_t i = 0; i < std::size_t(w) * std::size_t(h); ++i)
          for (std::size_t c = 0; c < 3; ++c) p.rgba[i * 4 + c] = shown(p.light[i * 3 + c]);
        return p;
      }
      default: break;
    }
    int w = 0, h = 0, n = 0;
    stbi_uc* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(b.data()), int(b.size()), &w, &h, &n, 4);
    if (!px) throw Bad("it is no picture " AK_APP_NAME " can read");
    Picture p;
    p.width = w, p.height = h;
    p.rgba.assign(px, px + std::size_t(w) * std::size_t(h) * 4);
    stbi_image_free(px);
    return p;
  } catch (const std::exception& e) {
    say(e.what());
  }
  return std::nullopt;
}

bool size(const std::string& b, int& w, int& h) {
  int n = 0;
  const Kind k = kindOf(b);
  if (k == Kind::Other || k == Kind::Hdr) return stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(b.data()), int(b.size()), &w, &h, &n) != 0;
  if (k == Kind::Dds) {
    if (b.size() < 128) return false;
    In in{b};
    h = int(in.u32(12)), w = int(in.u32(16));
    return w > 0 && h > 0;
  }
  const auto p = decode(b);
  if (p) w = p->width, h = p->height;
  return p.has_value();
}

const std::vector<std::string>& extensions() {
  static const std::vector<std::string> e = {"png", "jpg", "jpeg", "bmp", "tga", "tif", "tiff", "hdr", "exr", "dds", "gif", "psd"};
  return e;
}

std::string png(int w, int h, const std::vector<std::uint8_t>& rgba) {
  std::string out;
  stbi_write_png_to_func([](void* to, void* data, int n) { static_cast<std::string*>(to)->append(static_cast<char*>(data), std::size_t(n)); }, &out, w, h, 4, rgba.data(), 4 * w);
  return out;
}

// ---- adjustments ------------------------------------------------------------------------------------

void adjust(const TextureMap2D& t, std::vector<std::uint8_t>& px) {
  if (!t.adjusted()) return;
  // The same for red, green and blue: worked out once for each of the 256 values.
  std::uint8_t table[256];
  for (int i = 0; i < 256; ++i) {
    double v = std::clamp(i / 255.0, std::min(t.low, t.high), std::max(t.low, t.high));
    v = std::clamp(v * t.multiply, 0.0, 1.0);
    if (t.gamma > 0 && t.gamma != 1) v = std::pow(v, 1 / t.gamma);
    if (t.gain != 0.5) {   // 0.5 changes nothing; more pulls dark and bright apart
      const double g = std::clamp(t.gain, 0.01, 0.99), e = std::log(1 - g) / std::log(0.5);
      v = v < 0.5 ? 0.5 * std::pow(2 * v, e) : 1 - 0.5 * std::pow(2 - 2 * v, e);
    }
    table[i] = byteOf(v * 255);
  }
  const bool colour = t.saturation != 1 || t.hue != 0;
  const double q = t.hue * 3.14159265358979323846 / 180, c = std::cos(q), s = std::sin(q), k = (1 - c) / 3, r3 = s / std::sqrt(3.0);
  for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
    if (t.mask) {
      const double d = std::max({std::abs(px[i] - t.maskColor.r), std::abs(px[i + 1] - t.maskColor.g), std::abs(px[i + 2] - t.maskColor.b)}) / 255.0;
      if (d <= t.maskTolerance + 1e-9) px[i + 3] = 0;
    }
    for (int j = 0; j < 3; ++j) px[i + std::size_t(j)] = table[px[i + std::size_t(j)]];
    if (!colour) continue;
    const double r = px[i], g = px[i + 1], b = px[i + 2];
    // Turned about the grey line, then drawn from or towards grey.
    double v[3] = {r * (c + k) + g * (k - r3) + b * (k + r3), r * (k + r3) + g * (c + k) + b * (k - r3), r * (k - r3) + g * (k + r3) + b * (c + k)};
    const double grey = 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
    for (int j = 0; j < 3; ++j) px[i + std::size_t(j)] = byteOf(grey + (v[j] - grey) * t.saturation);
  }
}

std::string adjustKey(const TextureMap2D& t) {
  if (!t.adjusted()) return "";
  std::ostringstream o;
  o << t.gamma << ' ' << t.multiply << ' ' << t.gain << ' ' << t.saturation << ' ' << t.hue << ' ' << t.low << ' ' << t.high;
  if (t.mask) o << ' ' << t.maskColor.toHex() << ' ' << t.maskTolerance;
  return o.str();
}

}  // namespace ak::pictures
