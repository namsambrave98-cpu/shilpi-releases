#if !defined(_WIN32)
#include <akriti/ai/pipe.hpp>

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <libproc.h>
#include <sys/sysctl.h>
#endif

namespace ak::pipe {

namespace {

std::string folder() {
  std::string base;
  if (const char* e = std::getenv("AKRITI_LINK_DIR")) base = e;
  else if (const char* r = std::getenv("XDG_RUNTIME_DIR"); r && *r) base = std::string(r) + "/akriti";
  else base = "/tmp/akriti-" + std::to_string(getuid());
  mkdir(base.c_str(), 0700);
  // The folder must be ours and closed to others, or somebody else could stand in for the app.
  struct stat st {};
  if (lstat(base.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077) != 0) return {};
  return base;
}

bool addressOf(const std::string& channel, int slot, sockaddr_un& a) {
  std::string dir = folder();
  if (dir.empty()) return false;
  std::string p = dir + "/" + channel + "-" + std::to_string(slot) + ".sock";
  std::memset(&a, 0, sizeof a);
  a.sun_family = AF_UNIX;
  if (p.size() >= sizeof a.sun_path) return false;
  std::memcpy(a.sun_path, p.c_str(), p.size() + 1);
  return true;
}

// Room for a whole large answer: macOS gives a local socket only 8 KB, and a send then waits for
// the reader every 8 KB (for ever, where the reader is on the same thread).
void roomy(int fd) {
  const int n = 1 << 20;
  setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &n, sizeof n);
  setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &n, sizeof n);
}

// The user and process at the other end.
bool credentials(int fd, uid_t& uid, pid_t& pid) {
#if defined(__APPLE__)
  gid_t gid;
  if (getpeereid(fd, &uid, &gid) != 0) return false;
  socklen_t n = sizeof pid;
  if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &n) != 0) pid = 0;
  return true;
#else
  ucred c{};
  socklen_t n = sizeof c;
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &c, &n) != 0) return false;
  uid = c.uid;
  pid = c.pid;
  return true;
#endif
}

std::string pathOf(pid_t pid) {
  if (pid <= 0) return {};
#if defined(__APPLE__)
  char buf[PROC_PIDPATHINFO_MAXSIZE];
  int n = proc_pidpath(pid, buf, sizeof buf);
  return n > 0 ? std::string(buf, std::size_t(n)) : std::string();
#else
  char buf[4096];
  auto n = readlink(("/proc/" + std::to_string(pid) + "/exe").c_str(), buf, sizeof buf);
  return n > 0 ? std::string(buf, std::size_t(n)) : std::string();
#endif
}

pid_t parentOf(pid_t pid) {
#if defined(__APPLE__)
  proc_bsdinfo i{};
  return proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &i, sizeof i) == int(sizeof i) ? pid_t(i.pbi_ppid) : 0;
#else
  std::ifstream f("/proc/" + std::to_string(pid) + "/stat");
  std::string s;
  std::getline(f, s);
  auto close = s.rfind(')');  // the name in brackets may hold spaces
  if (close == std::string::npos) return 0;
  std::istringstream ss(s.substr(close + 1));
  char state;
  long ppid = 0;
  ss >> state >> ppid;
  return pid_t(ppid);
#endif
}

bool isShell(const std::string& path) {
  auto n = programName(path);
  for (const char* s : {"sh", "bash", "dash", "zsh", "fish", "env"})
    if (n == s) return true;
  return false;
}

std::string launcherOf(pid_t pid) {
  std::string last;
  for (int i = 0; i < 6; ++i) {
    pid = parentOf(pid);
    if (pid <= 1) break;
    auto p = pathOf(pid);
    if (p.empty()) break;
    last = p;
    if (!isShell(p)) break;
  }
  return last;
}

bool sendAll(int fd, const char* p, std::size_t n) {
  while (n) {
    auto k = ::send(fd, p, n, MSG_NOSIGNAL);
    if (k < 0 && errno == EINTR) continue;
    if (k <= 0) return false;
    p += k;
    n -= std::size_t(k);
  }
  return true;
}

// Take complete lines out of a buffer.
template <class F>
bool takeLines(std::string& buf, F f) {
  std::size_t a = 0;
  for (std::size_t b; (b = buf.find('\n', a)) != std::string::npos; a = b + 1) {
    std::string l = buf.substr(a, b - a);
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty()) f(l);
  }
  buf.erase(0, a);
  return buf.size() <= kMaxLine;
}

}  // namespace

struct Server::Impl {
  struct Conn {
    int fd = -1;
    Peer peer;
    std::mutex write;
    std::thread thread;
    std::atomic<bool> done{false};
  };
  int fd = -1, lock = -1, slot = -1;
  int wake[2]{-1, -1};
  std::string path, error;
  std::thread accepter;
  std::mutex m;
  std::map<std::uint64_t, std::shared_ptr<Conn>> conns;
  std::uint64_t next = 1;
  OnLine onLine;
  OnClose onClose;
  std::atomic<bool> stopping{false};

  void serve(std::shared_ptr<Conn> c) {
    std::string buf;
    std::vector<char> tmp(65536);
    for (;;) {
      auto n = ::recv(c->fd, tmp.data(), tmp.size(), 0);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) break;
      buf.append(tmp.data(), std::size_t(n));
      if (!takeLines(buf, [&](const std::string& l) { onLine(c->peer, l); })) break;
    }
    if (onClose) onClose(c->peer);
    c->done = true;
  }

  void reap(bool all) {
    std::vector<std::shared_ptr<Conn>> gone;
    {
      std::lock_guard g(m);
      for (auto it = conns.begin(); it != conns.end();) {
        if (all) ::shutdown(it->second->fd, SHUT_RDWR);
        if (all || it->second->done) gone.push_back(it->second), it = conns.erase(it);
        else ++it;
      }
    }
    for (auto& c : gone) {
      if (c->thread.joinable()) c->thread.join();
      std::lock_guard g(c->write);
      ::close(c->fd);
      c->fd = -1;
    }
  }

  void acceptLoop() {
    while (!stopping) {
      pollfd p[2]{{fd, POLLIN, 0}, {wake[0], POLLIN, 0}};
      if (::poll(p, 2, 1000) < 0 && errno != EINTR) break;
      reap(false);
      if (stopping || !(p[0].revents & POLLIN)) continue;
      int s = ::accept(fd, nullptr, nullptr);
      if (s < 0) continue;
      fcntl(s, F_SETFD, FD_CLOEXEC);
      roomy(s);
      uid_t uid;
      pid_t pid = 0;
      bool full;
      {
        std::lock_guard g(m);
        full = conns.size() >= 32;
      }
      if (full || !credentials(s, uid, pid) || uid != getuid()) {
        ::close(s);
        continue;
      }
      auto c = std::make_shared<Conn>();
      c->fd = s;
      c->peer.pid = (unsigned long)pid;
      c->peer.program = pathOf(pid);
      c->peer.launcher = launcherOf(pid);
      std::lock_guard g(m);
      c->peer.id = next++;
      conns[c->peer.id] = c;
      c->thread = std::thread([this, c] { serve(c); });
    }
  }
};

Server::Server() : impl_(std::make_unique<Impl>()) {}
Server::~Server() { stop(); }

bool Server::start(const std::string& channel, OnLine onLine, OnClose onClose) {
  stop();
  auto& s = *impl_;
  s.stopping = false;
  s.onLine = std::move(onLine);
  s.onClose = std::move(onClose);
  s.error = "no free slot";
  for (int i = 0; i < kSlots; ++i) {
    sockaddr_un a;
    if (!addressOf(channel, i, a)) {
      s.error = "the connection folder is missing or open to other users";
      return false;
    }
    // A lock file says whether the slot is in use; a socket left by a crash is replaced.
    int lock = ::open((std::string(a.sun_path) + ".lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock < 0) continue;
    if (::flock(lock, LOCK_EX | LOCK_NB) != 0) {
      ::close(lock);
      continue;
    }
    ::unlink(a.sun_path);
    int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::chmod(a.sun_path, 0600) != 0 ||
        ::listen(fd, 8) != 0) {
      s.error = std::strerror(errno);
      if (fd >= 0) ::close(fd);
      ::close(lock);
      continue;
    }
    if (::pipe(s.wake) != 0) s.wake[0] = s.wake[1] = -1;
    s.fd = fd;
    s.lock = lock;
    s.slot = i;
    s.path = a.sun_path;
    s.error.clear();
    s.accepter = std::thread([&s] { s.acceptLoop(); });
    return true;
  }
  return false;
}

void Server::stop() {
  auto& s = *impl_;
  if (s.fd < 0) return;
  s.stopping = true;
  if (s.wake[1] >= 0) (void)!::write(s.wake[1], "x", 1);
  if (s.accepter.joinable()) s.accepter.join();
  s.reap(true);
  ::close(s.fd);
  ::unlink(s.path.c_str());
  ::close(s.lock);
  for (int& w : s.wake)
    if (w >= 0) ::close(w), w = -1;
  s.fd = s.lock = s.slot = -1;
}

bool Server::running() const { return impl_->fd >= 0; }
int Server::slot() const { return impl_->slot; }
std::string Server::error() const { return impl_->error; }

bool Server::send(std::uint64_t peer, const std::string& line) {
  std::shared_ptr<Impl::Conn> c;
  {
    std::lock_guard g(impl_->m);
    auto it = impl_->conns.find(peer);
    if (it == impl_->conns.end()) return false;
    c = it->second;
  }
  std::lock_guard g(c->write);
  return c->fd >= 0 && sendAll(c->fd, (line + "\n").c_str(), line.size() + 1);
}

void Server::drop(std::uint64_t peer) {
  std::lock_guard g(impl_->m);
  auto it = impl_->conns.find(peer);
  if (it != impl_->conns.end()) ::shutdown(it->second->fd, SHUT_RDWR);
}

struct Client::Impl {
  int fd = -1;
  std::string buf;
  std::mutex write;
  ~Impl() {
    if (fd >= 0) ::close(fd);
  }
};

Client::Client(std::unique_ptr<Impl> i) : impl_(std::move(i)) {}
Client::~Client() = default;

std::unique_ptr<Client> Client::connect(const std::string& channel, int slot) {
  sockaddr_un a;
  if (!addressOf(channel, slot, a)) return nullptr;
  auto i = std::make_unique<Impl>();
  i->fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (i->fd < 0) return nullptr;
  fcntl(i->fd, F_SETFD, FD_CLOEXEC);
  roomy(i->fd);
  if (::connect(i->fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return nullptr;
  uid_t uid;
  pid_t pid;
  if (!credentials(i->fd, uid, pid) || uid != getuid()) return nullptr;
  return std::unique_ptr<Client>(new Client(std::move(i)));
}

bool Client::send(const std::string& line) {
  std::lock_guard g(impl_->write);
  return sendAll(impl_->fd, (line + "\n").c_str(), line.size() + 1);
}

Client::Got Client::receive(std::string& line, int timeoutMs) {
  std::vector<char> tmp(65536);
  for (;;) {
    auto b = impl_->buf.find('\n');
    if (b != std::string::npos) {
      line = impl_->buf.substr(0, b);
      impl_->buf.erase(0, b + 1);
      return Got::Line;
    }
    if (impl_->buf.size() > kMaxLine) return Got::Closed;
    pollfd p{impl_->fd, POLLIN, 0};
    int r = ::poll(&p, 1, timeoutMs);
    if (r < 0 && errno == EINTR) continue;
    if (r == 0) return Got::Timeout;
    if (r < 0) return Got::Closed;
    auto n = ::recv(impl_->fd, tmp.data(), tmp.size(), 0);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return Got::Closed;
    impl_->buf.append(tmp.data(), std::size_t(n));
  }
}

void Client::close() { ::shutdown(impl_->fd, SHUT_RDWR); }

}  // namespace ak::pipe
#endif
