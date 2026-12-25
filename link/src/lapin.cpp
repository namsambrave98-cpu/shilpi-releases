#include <akriti/link/lapin.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <random>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace ak::link {
namespace {

#if defined(_WIN32)
using Socket = SOCKET;
constexpr Socket kNone = INVALID_SOCKET;
void closeSocket(Socket s) { ::closesocket(s); }
void blocking(Socket s, bool on) {
  u_long mode = on ? 0 : 1;
  ::ioctlsocket(s, FIONBIO, &mode);
}
bool connectPending() { return ::WSAGetLastError() == WSAEWOULDBLOCK; }
void startSockets() {
  static std::once_flag once;
  std::call_once(once, [] {
    WSADATA d;
    ::WSAStartup(MAKEWORD(2, 2), &d);
  });
}
#else
using Socket = int;
constexpr Socket kNone = -1;
void closeSocket(Socket s) { ::close(s); }
void blocking(Socket s, bool on) {
  const int f = ::fcntl(s, F_GETFL, 0);
  ::fcntl(s, F_SETFL, on ? (f & ~O_NONBLOCK) : (f | O_NONBLOCK));
}
bool connectPending() { return errno == EINPROGRESS; }
void startSockets() {}
#endif

// Waits until the socket can be read (or written); false when the time runs out.
bool ready(Socket s, bool toWrite, int ms) {
  fd_set set, bad;
  FD_ZERO(&set);
  FD_ZERO(&bad);
  FD_SET(s, &set);
  FD_SET(s, &bad);
  timeval t{ms / 1000, (ms % 1000) * 1000};
  return ::select(int(s) + 1, toWrite ? nullptr : &set, toWrite ? &set : nullptr, &bad, &t) > 0;
}

constexpr std::size_t kMaxMessage = std::size_t(256) << 20;

}  // namespace

std::string base64(const void* data, std::size_t size) {
  static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const auto* p = static_cast<const unsigned char*>(data);
  std::string out;
  out.reserve((size + 2) / 3 * 4);
  for (std::size_t i = 0; i < size; i += 3) {
    const std::size_t left = size - i;
    const std::uint32_t v = std::uint32_t(p[i]) << 16 | (left > 1 ? std::uint32_t(p[i + 1]) << 8 : 0) | (left > 2 ? p[i + 2] : 0);
    out += A[v >> 18];
    out += A[(v >> 12) & 63];
    out += left > 1 ? A[(v >> 6) & 63] : '=';
    out += left > 2 ? A[v & 63] : '=';
  }
  return out;
}

std::string lapinMessage(const std::string& m) {
  if (m.size() < 8 || m.compare(0, 4, "LPF1") != 0) return m;
  std::size_t n = 0;
  for (int i = 3; i >= 0; --i) n = n << 8 | static_cast<unsigned char>(m[4 + i]);
  return m.substr(8, std::min(n, m.size() - 8));
}

struct LapinSocket::Impl {
  Socket s = kNone;
  std::string early;  // read past the handshake's end
  std::mt19937 random{std::random_device{}()};

  bool write(const char* p, std::size_t n) {
#if defined(MSG_NOSIGNAL)
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    while (n) {
      const auto put = ::send(s, p, int(std::min<std::size_t>(n, 1u << 20)), flags);
      if (put <= 0) return false;
      p += put;
      n -= std::size_t(put);
    }
    return true;
  }

  // Appends up to `most` bytes that arrive within the time.
  bool more(std::string& to, std::size_t most, int ms) {
    char buffer[65536];
    if (!ready(s, false, ms)) return false;
    const auto got = ::recv(s, buffer, int(std::min(most, sizeof buffer)), 0);
    if (got <= 0) return false;
    to.append(buffer, std::size_t(got));
    return true;
  }

  bool read(std::string& to, std::size_t n, int ms) {
    to.clear();
    const std::size_t had = std::min(n, early.size());
    to.assign(early, 0, had);
    early.erase(0, had);
    while (to.size() < n)
      if (!more(to, n - to.size(), ms)) return false;
    return true;
  }

  // One frame from the client, masked as the protocol asks.
  bool frame(int opcode, const std::string& payload) {
    std::string out;
    out.reserve(payload.size() + 14);
    out += char(0x80 | opcode);
    const std::uint64_t n = payload.size();
    if (n < 126) out += char(0x80 | n);
    else {
      const int bytes = n < 65536 ? 2 : 8;
      out += char(0x80 | (bytes == 2 ? 126 : 127));
      for (int i = bytes - 1; i >= 0; --i) out += char((n >> (8 * i)) & 0xff);
    }
    const std::uint32_t key = random();
    char mask[4];
    std::memcpy(mask, &key, 4);
    out.append(mask, 4);
    for (std::size_t i = 0; i < payload.size(); ++i) out += char(payload[i] ^ mask[i & 3]);
    return write(out.data(), out.size());
  }
};

LapinSocket::LapinSocket(std::unique_ptr<Impl> impl) : d_(std::move(impl)) {}

LapinSocket::~LapinSocket() {
  if (d_->s != kNone) closeSocket(d_->s);
}

std::unique_ptr<LapinSocket> LapinSocket::open(int port, int timeoutMs) {
  startSockets();
  auto impl = std::make_unique<Impl>();
  impl->s = ::socket(AF_INET, SOCK_STREAM, 0);
  if (impl->s == kNone) return nullptr;
  std::unique_ptr<LapinSocket> out(new LapinSocket(std::move(impl)));  // closes on every way out
  Impl& d = *out->d_;
#if defined(SO_NOSIGPIPE)
  int on = 1;
  ::setsockopt(d.s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(static_cast<std::uint16_t>(port));
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  blocking(d.s, false);
  if (::connect(d.s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
    if (!connectPending() || !ready(d.s, true, timeoutMs)) return nullptr;
    int error = 0;
    socklen_t n = sizeof error;
    if (::getsockopt(d.s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &n) != 0 || error != 0) return nullptr;
  }
  blocking(d.s, true);

  unsigned char nonce[16];
  for (auto& b : nonce) b = static_cast<unsigned char>(d.random());
  const std::string hello = "GET /ws HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                            "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + base64(nonce, sizeof nonce) +
                            "\r\nSec-WebSocket-Version: 13\r\n\r\n";
  if (!d.write(hello.data(), hello.size())) return nullptr;
  std::string head;
  std::size_t end;
  while ((end = head.find("\r\n\r\n")) == std::string::npos)
    if (head.size() > 16384 || !d.more(head, 4096, timeoutMs)) return nullptr;
  if (head.rfind("HTTP/1.1 101", 0) != 0) return nullptr;
  d.early = head.substr(end + 4);
  return out;
}

bool LapinSocket::send(const std::string& text) { return d_->frame(0x1, text); }

bool LapinSocket::receive(std::string& out, int timeoutMs) {
  out.clear();
  std::string head, payload;
  for (;;) {
    if (!d_->read(head, 2, timeoutMs)) return false;
    const unsigned char b0 = head[0], b1 = head[1];
    std::uint64_t n = b1 & 0x7f;
    if (n >= 126) {
      std::string ext;
      if (!d_->read(ext, n == 126 ? 2 : 8, timeoutMs)) return false;
      n = 0;
      for (unsigned char c : ext) n = n << 8 | c;
    }
    if ((b1 & 0x80) || n > kMaxMessage || out.size() + n > kMaxMessage) return false;  // a server never masks
    if (!d_->read(payload, std::size_t(n), timeoutMs)) return false;
    const int opcode = b0 & 0x0f;
    if (opcode == 0x8) return false;
    if (opcode == 0x9) {
      if (!d_->frame(0xA, payload)) return false;
      continue;
    }
    if (opcode == 0xA) continue;
    out += payload;
    if (b0 & 0x80) return true;
  }
}

}  // namespace ak::link
