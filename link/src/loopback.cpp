#include <akriti/link/loopback.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <stdexcept>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace ak::link {

namespace fs = std::filesystem;

namespace {

#if defined(_WIN32)
using Socket = SOCKET;
constexpr Socket kNone = INVALID_SOCKET;
constexpr int kShutdownBoth = SD_BOTH;
void closeSocket(Socket s) { ::closesocket(s); }
int waitReadable(Socket s, int ms) {
  WSAPOLLFD p{s, POLLRDNORM, 0};
  return ::WSAPoll(&p, 1, ms);
}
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
constexpr int kShutdownBoth = SHUT_RDWR;
void closeSocket(Socket s) { ::close(s); }
int waitReadable(Socket s, int ms) {
  pollfd p{s, POLLIN, 0};
  int r;
  do r = ::poll(&p, 1, ms);
  while (r < 0 && errno == EINTR);
  return r;
}
void startSockets() {}
#endif

void tune(Socket s) {
  int on = 1;
  ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
#if defined(SO_NOSIGPIPE)
  ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
#if !defined(_WIN32)
  ::fcntl(s, F_SETFD, FD_CLOEXEC);
#endif
}

sockaddr_in localAddress(int port) {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(static_cast<std::uint16_t>(port));
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return a;
}

void put32(std::string& s, std::size_t v) {
  for (int i = 0; i < 4; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}
std::size_t get32(const unsigned char* p) {
  return std::size_t(p[0]) | std::size_t(p[1]) << 8 | std::size_t(p[2]) << 16 | std::size_t(p[3]) << 24;
}

}  // namespace

std::string frameHead(const Frame& f) {
  if (f.json.size() > kMaxJson || f.bytes.size() > kMaxBytes) throw std::length_error("frame too large");
  std::string h = "AKL1";
  put32(h, f.json.size());
  put32(h, f.bytes.size());
  return h + f.json;
}

struct Connection::Impl {
  Socket s = kNone;
  std::mutex writing;
  std::atomic<bool> closed{false};

  bool readAll(void* to, std::size_t n, int timeoutMs) {
    char* p = static_cast<char*>(to);
    while (n) {
      if (timeoutMs > 0 && waitReadable(s, timeoutMs) <= 0) return false;
      int chunk = int(std::min<std::size_t>(n, 1u << 20));
      auto got = ::recv(s, p, chunk, 0);
#if !defined(_WIN32)
      if (got < 0 && errno == EINTR) continue;
#endif
      if (got <= 0) return false;
      p += got;
      n -= std::size_t(got);
    }
    return true;
  }
  bool writeAll(const void* from, std::size_t n) {
    const char* p = static_cast<const char*>(from);
#if defined(MSG_NOSIGNAL)
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    while (n) {
      int chunk = int(std::min<std::size_t>(n, 1u << 20));
      auto put = ::send(s, p, chunk, flags);
#if !defined(_WIN32)
      if (put < 0 && errno == EINTR) continue;
#endif
      if (put <= 0) return false;
      p += put;
      n -= std::size_t(put);
    }
    return true;
  }
};

Connection::Connection(std::unique_ptr<Impl> i) : d_(std::move(i)) {}

Connection::~Connection() {
  close();
  if (d_->s != kNone) closeSocket(d_->s);
}

void Connection::close() {
  // Only shuts the traffic down; the handle itself goes when no thread uses it any more.
  if (!d_->closed.exchange(true) && d_->s != kNone) ::shutdown(d_->s, kShutdownBoth);
}

bool Connection::read(Frame& out, int timeoutMs, std::size_t limit) {
  unsigned char head[12];
  if (d_->closed || !d_->readAll(head, sizeof head, timeoutMs)) return false;
  if (std::memcmp(head, "AKL1", 4) != 0) return false;
  std::size_t nj = get32(head + 4), nb = get32(head + 8);
  if (nj > kMaxJson || nb > kMaxBytes || nj + nb > limit) return false;
  out.json.resize(nj);
  out.bytes.resize(nb);
  return (!nj || d_->readAll(out.json.data(), nj, timeoutMs)) && (!nb || d_->readAll(out.bytes.data(), nb, timeoutMs));
}

bool Connection::write(const Frame& f) {
  std::string head = frameHead(f);
  std::lock_guard lock(d_->writing);
  if (d_->closed) return false;
  return d_->writeAll(head.data(), head.size()) && (f.bytes.empty() || d_->writeAll(f.bytes.data(), f.bytes.size()));
}

std::shared_ptr<Connection> Connection::open(int port) {
  startSockets();
  Socket s = ::socket(AF_INET, SOCK_STREAM, 0);
  if (s == kNone) return nullptr;
  sockaddr_in a = localAddress(port);
  if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
    closeSocket(s);
    return nullptr;
  }
  tune(s);
  auto i = std::make_unique<Impl>();
  i->s = s;
  return std::shared_ptr<Connection>(new Connection(std::move(i)));
}

struct Listener::Impl {
  Socket s = kNone;
  int port = 0;
  std::atomic<bool> closed{false};
};

Listener::Listener() : d_(std::make_unique<Impl>()) {
  startSockets();
  d_->s = ::socket(AF_INET, SOCK_STREAM, 0);
  if (d_->s == kNone) throw std::runtime_error("no local connections on this system");
#if defined(_WIN32)
  // Nobody else may share the port.
  int on = 1;
  ::setsockopt(d_->s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
#else
  ::fcntl(d_->s, F_SETFD, FD_CLOEXEC);
#endif
  sockaddr_in a = localAddress(0);
  socklen_t n = sizeof a;
  if (::bind(d_->s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::listen(d_->s, 4) != 0 ||
      ::getsockname(d_->s, reinterpret_cast<sockaddr*>(&a), &n) != 0) {
    closeSocket(d_->s);
    d_->s = kNone;
    throw std::runtime_error("could not open a local connection");
  }
  d_->port = ntohs(a.sin_port);
}

Listener::~Listener() {
  close();
  if (d_->s != kNone) closeSocket(d_->s);
}

int Listener::port() const { return d_->port; }

void Listener::close() { d_->closed = true; }

std::shared_ptr<Connection> Listener::accept(int timeoutMs) {
  // Short waits, so close() from another thread is noticed.
  for (int left = timeoutMs; left > 0 && !d_->closed; left -= 100) {
    if (waitReadable(d_->s, std::min(left, 100)) <= 0) continue;
    if (d_->closed) break;
    Socket c = ::accept(d_->s, nullptr, nullptr);
    if (c == kNone) continue;
    tune(c);
    auto i = std::make_unique<Connection::Impl>();
    i->s = c;
    return std::shared_ptr<Connection>(new Connection(std::move(i)));
  }
  return nullptr;
}

std::string randomKey() {
  // std::random_device reads the system's random source on every platform Akriti is built for.
  std::random_device rd;
  static const char* hex = "0123456789abcdef";
  std::string k;
  for (int i = 0; i < 8; ++i) {
    std::uint32_t v = rd();
    for (int j = 0; j < 8; ++j, v >>= 4) k.push_back(hex[v & 15]);
  }
  return k;
}

bool sameKey(const std::string& a, const std::string& b) {
  if (a.size() != b.size() || a.empty()) return false;
  unsigned diff = 0;
  for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
  return diff == 0;
}

bool writePrivateFile(const std::string& path, const std::string& text) {
  fs::path target{std::u8string(path.begin(), path.end())}, temp = target;
  temp += ".new";
  std::error_code ec;
  fs::remove(temp, ec);
#if defined(_WIN32)
  // The profile folder already belongs to this user alone.
  {
    std::ofstream f(temp, std::ios::binary | std::ios::trunc);
    f << text;
    if (!f.flush()) return false;
  }
#else
  int fd = ::open(temp.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
  if (fd < 0) return false;
  bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
  ::close(fd);
  if (!ok) return false;
#endif
  fs::rename(temp, target, ec);
  return !ec;
}

std::string userFolder() {
  fs::path p;
#if defined(_WIN32)
  if (const wchar_t* e = ::_wgetenv(L"AKRITI_HOME")) p = e;
  else if (const wchar_t* a = ::_wgetenv(L"LOCALAPPDATA")) p = fs::path(a) / "Akriti";
#else
  if (const char* e = std::getenv("AKRITI_HOME")) p = e;
  else if (const char* h = std::getenv("HOME")) p = fs::path(h) / ".local" / "share" / "akriti";
#endif
  else p = fs::temp_directory_path() / "akriti";
  std::error_code ec;
  fs::create_directories(p, ec);
  auto u = p.u8string();
  return std::string(u.begin(), u.end());
}

}  // namespace ak::link
