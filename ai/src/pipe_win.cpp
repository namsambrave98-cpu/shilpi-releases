#if defined(_WIN32)
#include <akriti/ai/pipe.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <sddl.h>
#include <tlhelp32.h>

#include <atomic>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace ak::pipe {

namespace {

struct Handle {
  HANDLE h = nullptr;
  Handle() = default;
  explicit Handle(HANDLE x) : h(x == INVALID_HANDLE_VALUE ? nullptr : x) {}
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  ~Handle() {
    if (h) CloseHandle(h);
  }
  explicit operator bool() const { return h != nullptr; }
};

std::string utf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(std::size_t(n), 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

// The user a process runs as, as text (S-1-5-21-...).
std::wstring userOf(HANDLE process) {
  HANDLE t = nullptr;
  if (!OpenProcessToken(process, TOKEN_QUERY, &t)) return {};
  Handle token(t);
  DWORD n = 0;
  GetTokenInformation(t, TokenUser, nullptr, 0, &n);
  std::vector<BYTE> buf(n);
  if (!n || !GetTokenInformation(t, TokenUser, buf.data(), n, &n)) return {};
  LPWSTR s = nullptr;
  if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &s)) return {};
  std::wstring out = s;
  LocalFree(s);
  return out;
}

const std::wstring& me() {
  static const std::wstring u = userOf(GetCurrentProcess());
  return u;
}

bool sameUser(DWORD pid) {
  Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
  return p && !me().empty() && userOf(p.h) == me();
}

std::string pathOf(DWORD pid) {
  Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
  if (!p) return {};
  std::wstring buf(32768, 0);
  DWORD n = DWORD(buf.size());
  if (!QueryFullProcessImageNameW(p.h, 0, buf.data(), &n)) return {};
  buf.resize(n);
  return utf8(buf);
}

ULONGLONG startOf(DWORD pid) {
  Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
  FILETIME c, e, k, u;
  if (!p || !GetProcessTimes(p.h, &c, &e, &k, &u)) return 0;
  return (ULONGLONG(c.dwHighDateTime) << 32) | c.dwLowDateTime;
}

DWORD parentOf(DWORD pid) {
  Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
  if (!snap) return 0;
  PROCESSENTRY32W e{};
  e.dwSize = sizeof e;
  for (BOOL ok = Process32FirstW(snap.h, &e); ok; ok = Process32NextW(snap.h, &e))
    if (e.th32ProcessID == pid) {
      // Windows reuses numbers: a parent that started later than its child is another program.
      ULONGLONG child = startOf(pid), parent = startOf(e.th32ParentProcessID);
      return parent && child && parent <= child ? e.th32ParentProcessID : 0;
    }
  return 0;
}

bool isShell(const std::string& path) {
  std::string n = programName(path);
  for (auto& c : n) c = char(tolower((unsigned char)c));
  for (const char* s : {"cmd", "powershell", "pwsh", "conhost", "bash", "sh"})
    if (n == s) return true;
  return false;
}

std::string launcherOf(DWORD pid) {
  std::string last;
  for (int i = 0; i < 6; ++i) {
    pid = parentOf(pid);
    if (!pid) break;
    auto p = pathOf(pid);
    if (p.empty()) break;
    last = p;
    if (!isShell(p)) break;
  }
  return last;
}

std::wstring pipeName(const std::string& channel, int slot) {
  // The user's id in the name keeps two people signed in to one computer apart.
  return L"\\\\.\\pipe\\" + std::wstring(channel.begin(), channel.end()) + L"-" + me() + L"-" + std::to_wstring(slot);
}

// One overlapped read or write, given up when `stop` is set.
bool finish(HANDLE pipe, OVERLAPPED& o, HANDLE stop, DWORD& n, DWORD ms = INFINITE, bool* timedOut = nullptr) {
  HANDLE w[2]{o.hEvent, stop};
  DWORD r = WaitForMultipleObjects(stop ? 2 : 1, w, FALSE, ms);
  if (r == WAIT_OBJECT_0) return GetOverlappedResult(pipe, &o, &n, FALSE) != 0;
  if (r == WAIT_TIMEOUT && timedOut) *timedOut = true;
  CancelIoEx(pipe, &o);
  // The data may have arrived just before the cancel.
  if (GetOverlappedResult(pipe, &o, &n, TRUE)) {
    if (timedOut) *timedOut = false;
    return true;
  }
  return false;
}

bool writeAll(HANDLE pipe, HANDLE stop, const std::string& line) {
  std::string s = line + "\n";
  Handle ev(CreateEventW(nullptr, TRUE, FALSE, nullptr));
  std::size_t at = 0;
  while (at < s.size()) {
    OVERLAPPED o{};
    o.hEvent = ev.h;
    ResetEvent(ev.h);
    DWORD n = 0, want = DWORD(std::min<std::size_t>(s.size() - at, 65536));
    if (!WriteFile(pipe, s.data() + at, want, nullptr, &o) && GetLastError() != ERROR_IO_PENDING) return false;
    if (!finish(pipe, o, stop, n) || n == 0) return false;
    at += n;
  }
  return true;
}

}  // namespace

struct Server::Impl {
  struct Conn {
    HANDLE pipe = nullptr;
    HANDLE stop = nullptr;
    Peer peer;
    std::mutex write;
    std::thread thread;
    std::atomic<bool> done{false};
    ~Conn() {
      if (pipe) DisconnectNamedPipe(pipe), CloseHandle(pipe);
      if (stop) CloseHandle(stop);
    }
  };
  HANDLE first = nullptr;  // the instance waiting for the next caller
  HANDLE stopEvent = nullptr;
  HANDLE taken = nullptr;  // a named mutex per slot says that an app has it
  int slot = -1;
  std::wstring name;
  std::string error;
  PSECURITY_DESCRIPTOR sd = nullptr;
  std::thread accepter;
  std::mutex m;
  std::map<std::uint64_t, std::shared_ptr<Conn>> conns;
  std::uint64_t next = 1;
  OnLine onLine;
  OnClose onClose;

  HANDLE instance(bool firstOne) {
    SECURITY_ATTRIBUTES sa{sizeof sa, sd, FALSE};
    HANDLE h = CreateNamedPipeW(name.c_str(),
                                PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (firstOne ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, &sa);
    return h == INVALID_HANDLE_VALUE ? nullptr : h;
  }

  void serve(std::shared_ptr<Conn> c) {
    std::string buf;
    std::vector<char> tmp(65536);
    Handle ev(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    for (;;) {
      OVERLAPPED o{};
      o.hEvent = ev.h;
      ResetEvent(ev.h);
      DWORD n = 0;
      if (!ReadFile(c->pipe, tmp.data(), DWORD(tmp.size()), nullptr, &o) && GetLastError() != ERROR_IO_PENDING) break;
      if (!finish(c->pipe, o, c->stop, n) || n == 0) break;
      buf.append(tmp.data(), n);
      std::size_t a = 0;
      for (std::size_t b; (b = buf.find('\n', a)) != std::string::npos; a = b + 1) {
        std::string l = buf.substr(a, b - a);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) onLine(c->peer, l);
      }
      buf.erase(0, a);
      if (buf.size() > kMaxLine) break;
    }
    if (onClose) onClose(c->peer);
    c->done = true;
  }

  void reap(bool all) {
    std::vector<std::shared_ptr<Conn>> gone;
    {
      std::lock_guard g(m);
      for (auto it = conns.begin(); it != conns.end();) {
        if (all) SetEvent(it->second->stop);
        if (all || it->second->done) gone.push_back(it->second), it = conns.erase(it);
        else ++it;
      }
    }
    for (auto& c : gone)
      if (c->thread.joinable()) c->thread.join();
  }

  void acceptLoop() {
    Handle ev(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    for (;;) {
      if (!first) first = instance(false);
      if (!first) {
        if (WaitForSingleObject(stopEvent, 1000) == WAIT_OBJECT_0) return;
        continue;
      }
      OVERLAPPED o{};
      o.hEvent = ev.h;
      ResetEvent(ev.h);
      bool ok = ConnectNamedPipe(first, &o) != 0;
      if (!ok) {
        DWORD e = GetLastError(), n = 0;
        if (e == ERROR_PIPE_CONNECTED) ok = true;
        else if (e == ERROR_IO_PENDING) ok = finish(first, o, stopEvent, n);
      }
      if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) return;
      reap(false);
      HANDLE pipe = first;
      first = instance(false);  // keep one waiting, so callers are never refused
      ULONG pid = 0;
      std::size_t open;
      {
        std::lock_guard g(m);
        open = conns.size();
      }
      if (!ok || open >= 32 || !GetNamedPipeClientProcessId(pipe, &pid) || !sameUser(pid)) {
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
        continue;
      }
      auto c = std::make_shared<Conn>();
      c->pipe = pipe;
      c->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      c->peer.pid = pid;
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
  s.onLine = std::move(onLine);
  s.onClose = std::move(onClose);
  if (me().empty()) {
    s.error = "Windows did not say which user this is";
    return false;
  }
  // Full access for this user, none for anybody else.
  std::wstring rule = L"D:P(A;;GA;;;" + me() + L")";
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(rule.c_str(), SDDL_REVISION_1, &s.sd, nullptr)) {
    s.error = "could not limit the connection to this user";
    return false;
  }
  for (int i = 0; i < kSlots && !s.first; ++i) {
    s.name = pipeName(channel, i);
    HANDLE t = CreateMutexW(nullptr, FALSE, (L"Local\\" + s.name.substr(9)).c_str());
    if (t && GetLastError() != ERROR_ALREADY_EXISTS) s.first = s.instance(true);
    if (s.first) s.slot = i, s.taken = t;
    else if (t) CloseHandle(t);
  }
  if (!s.first) {
    s.error = "no free slot (Windows error " + std::to_string(GetLastError()) + ")";
    LocalFree(s.sd);
    s.sd = nullptr;
    return false;
  }
  s.error.clear();
  s.stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  s.accepter = std::thread([&s] { s.acceptLoop(); });
  return true;
}

void Server::stop() {
  auto& s = *impl_;
  if (s.slot < 0) return;
  SetEvent(s.stopEvent);
  if (s.accepter.joinable()) s.accepter.join();
  s.reap(true);
  if (s.first) CloseHandle(s.first);
  CloseHandle(s.stopEvent);
  CloseHandle(s.taken);
  LocalFree(s.sd);
  s.first = s.stopEvent = s.taken = nullptr;
  s.sd = nullptr;
  s.slot = -1;
}

bool Server::running() const { return impl_->slot >= 0; }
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
  return writeAll(c->pipe, c->stop, line);
}

void Server::drop(std::uint64_t peer) {
  std::lock_guard g(impl_->m);
  auto it = impl_->conns.find(peer);
  if (it != impl_->conns.end()) SetEvent(it->second->stop);
}

struct Client::Impl {
  Handle pipe, stop, ev;
  std::string buf;
  std::mutex write;
  explicit Impl(HANDLE p)
      : pipe(p), stop(CreateEventW(nullptr, TRUE, FALSE, nullptr)), ev(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
};

Client::Client(std::unique_ptr<Impl> i) : impl_(std::move(i)) {}
Client::~Client() = default;

std::unique_ptr<Client> Client::connect(const std::string& channel, int slot) {
  auto name = pipeName(channel, slot);
  HANDLE h = INVALID_HANDLE_VALUE;
  for (int tries = 0; tries < 3; ++tries) {
    // SQOS: whoever listens may learn who we are but not act as us.
    h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                    FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY) break;
    WaitNamedPipeW(name.c_str(), 500);
  }
  if (h == INVALID_HANDLE_VALUE) return nullptr;
  auto i = std::make_unique<Impl>(h);
  ULONG pid = 0;
  if (!GetNamedPipeServerProcessId(h, &pid) || !sameUser(pid)) return nullptr;  // somebody else's pipe
  return std::unique_ptr<Client>(new Client(std::move(i)));
}

bool Client::send(const std::string& line) {
  std::lock_guard g(impl_->write);
  return writeAll(impl_->pipe.h, impl_->stop.h, line);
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
    OVERLAPPED o{};
    o.hEvent = impl_->ev.h;
    ResetEvent(o.hEvent);
    DWORD n = 0;
    if (!ReadFile(impl_->pipe.h, tmp.data(), DWORD(tmp.size()), nullptr, &o) && GetLastError() != ERROR_IO_PENDING)
      return Got::Closed;
    bool timedOut = false;
    if (!finish(impl_->pipe.h, o, impl_->stop.h, n, timeoutMs < 0 ? INFINITE : DWORD(timeoutMs), &timedOut))
      return timedOut ? Got::Timeout : Got::Closed;
    if (n == 0) return Got::Closed;
    impl_->buf.append(tmp.data(), n);
  }
}

void Client::close() { SetEvent(impl_->stop.h); }

}  // namespace ak::pipe
#endif
