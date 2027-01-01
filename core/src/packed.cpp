// The packing of Design Studio's own files (.ish): plain gzip, so any unzip program opens one too. The text
// is packed in pieces that stand by themselves (gzip allows several in a row), so that several threads can
// pack and unpack them at once. Each piece says in its header how long it is, as the format provides for.
#include <akriti/io.hpp>

#include "in_parallel.hpp"
#include "squeeze.hpp"

#include <miniz.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>

namespace ak::io {

namespace {
constexpr std::size_t kPiece = std::size_t(1) << 20;
constexpr std::size_t kHead = 24, kTail = 8;   // the usual ten bytes, then a field of ours: "IS" and the packed and the plain size

[[noreturn]] void damaged() { throw std::runtime_error("the file is damaged: it could not be unpacked"); }

void put32(unsigned char* p, std::uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = static_cast<unsigned char>(v >> (8 * i)); }
std::uint32_t get32(const unsigned char* p) { return p[0] | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24; }

std::string packPiece(const char* from, std::size_t n) {
  std::string out(kHead + mz_compressBound(mz_ulong(n)) + 64, '\0');
  auto* p = reinterpret_cast<unsigned char*>(out.data());
  auto how = std::make_unique<tdefl_compressor>();
  // Level 2 packs these files to a seventh, nearly as small as level 6, in a quarter of the time.
  if (tdefl_init(how.get(), nullptr, nullptr, int(tdefl_create_comp_flags_from_zip_params(2, -15, MZ_DEFAULT_STRATEGY))) != TDEFL_STATUS_OKAY) throw std::runtime_error("the file could not be packed");
  std::size_t in = n, made = out.size() - kHead - kTail;
  if (tdefl_compress(how.get(), from, &in, p + kHead, &made, TDEFL_FINISH) != TDEFL_STATUS_DONE || in != n) throw std::runtime_error("the file could not be packed");
  static constexpr unsigned char kStart[16] = {0x1f, 0x8b, 8, 4, 0, 0, 0, 0, 0, 255, 12, 0, 'I', 'S', 8, 0};
  std::memcpy(p, kStart, 16);
  put32(p + 16, std::uint32_t(made)), put32(p + 20, std::uint32_t(n));
  put32(p + kHead + made, std::uint32_t(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(from), n)));
  put32(p + kHead + made + 4, std::uint32_t(n));
  out.resize(kHead + made + kTail);
  return out;
}

// One that another program packed: a single piece, or several, of lengths not known beforehand.
std::string unpackAny(const std::string& s) {
  const auto* p = reinterpret_cast<const unsigned char*>(s.data());
  std::string out;
  std::size_t at = 0;
  auto how = std::make_unique<tinfl_decompressor>();
  while (at < s.size()) {
    if (s.size() - at < 18 || p[at] != 0x1f || p[at + 1] != 0x8b || p[at + 2] != 8) {
      if (at) break;   // what some programs leave after the end
      damaged();
    }
    const int flags = p[at + 3];
    at += 10;
    if (flags & 4) at += 2 + std::size_t(p[at] | p[at + 1] << 8);
    for (int name : {8, 16})
      if (flags & name) {
        while (at < s.size() && p[at]) ++at;
        ++at;
      }
    if (flags & 2) at += 2;
    if (at + kTail > s.size()) damaged();
    const std::size_t start = out.size();
    tinfl_init(how.get());
    std::size_t made = 0;
    out.resize(start + std::max<std::size_t>(4 * (s.size() - at), 1 << 16));
    for (;;) {
      std::size_t in = s.size() - at, room = out.size() - start - made;
      auto* base = reinterpret_cast<unsigned char*>(out.data()) + start;
      const auto r = tinfl_decompress(how.get(), p + at, &in, base, base + made, &room, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
      at += in, made += room;
      if (r == TINFL_STATUS_DONE) break;
      if (r != TINFL_STATUS_HAS_MORE_OUTPUT) damaged();
      out.resize(start + 2 * (out.size() - start));
    }
    out.resize(start + made);
    if (at + kTail > s.size() || get32(p + at + 4) != std::uint32_t(made) ||
        get32(p + at) != std::uint32_t(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(out.data()) + start, made)))
      damaged();
    at += kTail;
  }
  return out;
}
}  // namespace

std::string squeeze(const std::string& text) {
  thread_local auto how = std::make_unique<tdefl_compressor>();
  std::string out(mz_compressBound(mz_ulong(text.size())) + 64, '\0');
  std::size_t in = text.size(), made = out.size();
  if (tdefl_init(how.get(), nullptr, nullptr, int(tdefl_create_comp_flags_from_zip_params(1, -15, MZ_DEFAULT_STRATEGY))) != TDEFL_STATUS_OKAY ||
      tdefl_compress(how.get(), text.data(), &in, out.data(), &made, TDEFL_FINISH) != TDEFL_STATUS_DONE)
    return {};
  return std::string(out.data(), made);
}

std::string unsqueeze(const std::string& packed, std::size_t size) {
  std::string out(size, '\0');
  const std::size_t made = tinfl_decompress_mem_to_mem(out.data(), size, packed.data(), packed.size(), TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  if (made != size) return {};
  return out;
}

bool isPacked(const std::string& bytes) { return bytes.size() > 2 && bytes[0] == '\x1f' && bytes[1] == '\x8b'; }

std::string packText(const std::string& text) {
  std::vector<std::string> pieces((text.size() + kPiece - 1) / kPiece);
  if (pieces.empty()) return packPiece("", 0);
  inParallel(pieces.size(), [&](std::size_t i) { pieces[i] = packPiece(text.data() + i * kPiece, std::min(kPiece, text.size() - i * kPiece)); });
  std::size_t n = 0;
  for (auto& p : pieces) n += p.size();
  std::string out;
  out.reserve(n);
  for (auto& p : pieces) out += p, p = {};
  return out;
}

std::string unpackText(const std::string& bytes) {
  if (!isPacked(bytes)) return bytes;
  const auto* p = reinterpret_cast<const unsigned char*>(bytes.data());
  struct Piece {
    std::size_t from, packed, to, plain;
  };
  std::vector<Piece> pieces;
  std::size_t at = 0, to = 0;
  while (at < bytes.size()) {
    // Anything but pieces of ours, to the last byte: another program's.
    if (bytes.size() - at < kHead + kTail || p[at] != 0x1f || p[at + 1] != 0x8b || p[at + 3] != 4 || std::memcmp(p + at + 10, "\x0c\0IS\x08\0", 6) != 0) return unpackAny(bytes);
    const Piece q{at + kHead, get32(p + at + 16), to, get32(p + at + 20)};
    if (q.plain > kPiece || q.packed > bytes.size() - at - kHead - kTail) damaged();
    pieces.push_back(q);
    at += kHead + q.packed + kTail, to += q.plain;
  }
  std::string out(to, '\0');
  inParallel(pieces.size(), [&](std::size_t i) {
    const Piece& q = pieces[i];
    auto* into = reinterpret_cast<unsigned char*>(out.data()) + q.to;
    const std::size_t made = tinfl_decompress_mem_to_mem(into, q.plain, p + q.from, q.packed, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (made != q.plain || get32(p + q.from + q.packed) != std::uint32_t(mz_crc32(MZ_CRC32_INIT, into, made))) damaged();
  });
  return out;
}

}  // namespace ak::io
