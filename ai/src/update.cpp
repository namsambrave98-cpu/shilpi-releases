#include <akriti/ai/update.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <vector>

namespace ak::ai {

namespace {
constexpr std::uint64_t kLargest = 512u << 20;  // a setup carries BIM: about 160 MB

bool numbers(const std::string& v, std::vector<unsigned long>& out) {
  if (v.empty() || v.size() > 32) return false;
  unsigned long n = 0;
  int digits = 0;
  for (char c : v + ".") {
    if (c >= '0' && c <= '9') {
      if (++digits > 8) return false;
      n = n * 10 + unsigned(c - '0');
    } else if (c == '.' && digits) {
      out.push_back(n), n = 0, digits = 0;
    } else {
      return false;
    }
  }
  return out.size() <= 4;
}
}  // namespace

bool newerVersion(const std::string& candidate, const std::string& current) {
  std::vector<unsigned long> a, b;
  if (!numbers(candidate, a) || !numbers(current, b)) return false;
  a.resize(4), b.resize(4);
  return a > b;
}

bool readManifest(const std::string& text, UpdateInfo& out, std::string& why) {
  out = {};
  auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_object()) return why = "the update list could not be read", false;
  auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
  out.version = str("version");
  out.url = str("url");
  out.sha256 = str("sha256");
  out.notes = str("notes");
  if (out.notes.size() > 4000) out.notes.resize(4000);
  if (j.contains("size") && j["size"].is_number_unsigned()) out.size = j["size"].get<std::uint64_t>();
  std::vector<unsigned long> v;
  // The version goes into a file name, so nothing but digits and dots.
  if (!numbers(out.version, v)) return why = "the update list has no usable version number", false;
  if (!addressAllowed(out.url)) return why = "the update list points to an address that is not https", false;
  for (auto& c : out.sha256) c = char(std::tolower((unsigned char)c));
  if (out.sha256.size() != 64 || out.sha256.find_first_not_of("0123456789abcdef") != std::string::npos)
    return why = "the update list has no checksum", false;
  if (out.size > kLargest) return why = "the update is larger than expected", false;
  return true;
}

std::string sha256Hex(const std::string& data) {
  static const std::uint32_t K[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
      0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
      0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
      0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
      0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
      0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  std::uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  auto rot = [](std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
  auto block = [&](const unsigned char* p) {
    std::uint32_t w[64], s[8];
    for (int i = 0; i < 16; ++i) w[i] = std::uint32_t(p[4 * i]) << 24 | std::uint32_t(p[4 * i + 1]) << 16 | std::uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; ++i)
      w[i] = w[i - 16] + (rot(w[i - 15], 7) ^ rot(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] + (rot(w[i - 2], 17) ^ rot(w[i - 2], 19) ^ (w[i - 2] >> 10));
    std::memcpy(s, h, sizeof s);
    for (int i = 0; i < 64; ++i) {
      const std::uint32_t t1 = s[7] + (rot(s[4], 6) ^ rot(s[4], 11) ^ rot(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
      const std::uint32_t t2 = (rot(s[0], 2) ^ rot(s[0], 13) ^ rot(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
      for (int k = 7; k > 0; --k) s[k] = s[k - 1];
      s[4] += t1;
      s[0] = t1 + t2;
    }
    for (int i = 0; i < 8; ++i) h[i] += s[i];
  };
  const auto* p = reinterpret_cast<const unsigned char*>(data.data());
  std::size_t left = data.size();
  for (; left >= 64; left -= 64, p += 64) block(p);
  unsigned char tail[128] = {0};
  if (left) std::memcpy(tail, p, left);
  tail[left] = 0x80;
  const std::size_t n = left < 56 ? 64 : 128;
  const std::uint64_t bits = std::uint64_t(data.size()) * 8;
  for (int i = 0; i < 8; ++i) tail[n - 1 - i] = static_cast<unsigned char>(bits >> (8 * i));
  block(tail);
  if (n == 128) block(tail + 64);
  std::string out;
  for (std::uint32_t x : h)
    for (int i = 28; i >= 0; i -= 4) out += "0123456789abcdef"[(x >> i) & 15];
  return out;
}

HttpReply httpGetFollowing(const std::string& url, const std::atomic<bool>& stop, std::size_t most) {
  std::string at = url;
  for (int hop = 0; hop < 6; ++hop) {
    HttpRequest q;
    q.url = at;
    q.most = most;
    HttpReply r = httpSend(q, stop);
    if (r.status < 300 || r.status >= 400 || r.location.empty()) return r;
    std::string next = r.location;
    if (next[0] == '/' && (next.size() < 2 || next[1] != '/')) next = at.substr(0, at.find('/', at.find("://") + 3)) + next;
    const bool down = at.rfind("https://", 0) == 0 && next.rfind("https://", 0) != 0;
    if (down || !addressAllowed(next)) return HttpReply{0, "", "the server sent us to an address that is not safe"};
    at = next;
  }
  return HttpReply{0, "", "the server redirected too many times"};
}

std::string checkForUpdate(const std::string& manifestUrl, const std::atomic<bool>& stop, UpdateInfo& info) {
  HttpReply r = httpGetFollowing(manifestUrl, stop);
  if (r.status == 0) return r.error.empty() ? "no answer" : r.error;
  if (r.status != 200) return "the update server answered " + std::to_string(r.status);
  std::string why;
  return readManifest(r.body, info, why) ? std::string() : why;
}

std::string downloadUpdate(const UpdateInfo& info, const std::filesystem::path& folder, const std::atomic<bool>& stop, std::filesystem::path& file) {
  namespace fs = std::filesystem;
  std::vector<unsigned long> v;
  if (!numbers(info.version, v)) return "bad version number";
  HttpReply r = httpGetFollowing(info.url, stop, std::size_t(kLargest));
  if (r.status == 0) return r.error.empty() ? "no answer" : r.error;
  if (r.status != 200) return "the update server answered " + std::to_string(r.status);
  if ((info.size && r.body.size() != info.size) || sha256Hex(r.body) != info.sha256)
    return "the downloaded file did not match its checksum, so it was thrown away";
  std::error_code ec;
  fs::create_directories(folder, ec);
  // Only the newest download is kept.
  for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.rfind("Design-Studio-Setup-", 0) == 0 || name.rfind("Shilpi-Setup-", 0) == 0) {
      std::error_code gone;
      fs::remove(it->path(), gone);
    }
  }
  file = folder / ("Design-Studio-Setup-" + info.version + ".exe");
  std::ofstream f(file, std::ios::binary | std::ios::trunc);
  f.write(r.body.data(), std::streamsize(r.body.size()));
  f.close();
  if (!f) return "the update could not be saved to this computer";
  return {};
}

}  // namespace ak::ai
