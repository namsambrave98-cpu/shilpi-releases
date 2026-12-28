#include <akriti/ai/child.hpp>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
extern char** environ;
#endif

namespace ak::proc {

namespace {
constexpr std::size_t kMaxLine = 64u << 20;

// Takes the first line out of what has arrived, without its end.
bool takeLine(std::string& buffer, std::string& line) {
  const auto at = buffer.find('\n');
  if (at == std::string::npos) return false;
  line = buffer.substr(0, at);
  if (!line.empty() && line.back() == '\r') line.pop_back();
  buffer.erase(0, at + 1);
  return true;
}
}  // namespace

#if defined(_WIN32)

namespace {
std::wstring wide(const std::string& s) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(std::size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}
// The way the C runtime takes a command line apart again.
void quote(std::wstring& line, const std::wstring& a) {
  if (!line.empty()) line += L' ';
  line += L'"';
  std::size_t slashes = 0;
  for (wchar_t c : a) {
    if (c == L'\\') ++slashes;
    else {
      if (c == L'"') line.append(slashes + 1, L'\\');
      slashes = 0;
    }
    line += c;
  }
  line.append(slashes, L'\\');
  line += L'"';
}
}  // namespace

struct Child::Impl {
  HANDLE process = nullptr, job = nullptr, in = nullptr, out = nullptr;
  std::string buffer;
};

std::unique_ptr<Child> Child::start(const std::string& program, const std::vector<std::string>& args, std::string& why, bool mergeErrors) {
  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
  HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
  if (!CreatePipe(&inRead, &inWrite, &sa, 0) || !CreatePipe(&outRead, &outWrite, &sa, 0)) {
    if (inRead) CloseHandle(inRead), CloseHandle(inWrite);
    why = "no pipe";
    return nullptr;
  }
  SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
  HANDLE err = outWrite;
  if (!mergeErrors) {
    HANDLE ours = GetStdHandle(STD_ERROR_HANDLE);
    if (!ours || ours == INVALID_HANDLE_VALUE || !DuplicateHandle(GetCurrentProcess(), ours, GetCurrentProcess(), &err, 0, TRUE, DUPLICATE_SAME_ACCESS))
      err = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
  }
  // Only these handles go to the other program: not this one's own input and output, and not
  // the pipes of another child started at the same moment.
  HANDLE pass[3] = {inRead, outWrite, err};
  const DWORD count = err == outWrite ? 2 : 3;
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
  std::vector<char> room(size);
  auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof si;
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdInput = inRead;
  si.StartupInfo.hStdOutput = outWrite;
  si.StartupInfo.hStdError = err;
  bool ok = InitializeProcThreadAttributeList(list, 1, 0, &size) &&
            UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, pass, count * sizeof(HANDLE), nullptr, nullptr);
  si.lpAttributeList = list;
  const std::wstring exe = wide(program);
  std::wstring line;
  quote(line, exe);
  for (auto& a : args) quote(line, wide(a));
  PROCESS_INFORMATION pi{};
  ok = ok && CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE,
                            CREATE_SUSPENDED | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &si.StartupInfo, &pi);
  if (!ok) why = "Windows error " + std::to_string(GetLastError());
  CloseHandle(inRead);
  if (err != outWrite && err != INVALID_HANDLE_VALUE) CloseHandle(err);
  CloseHandle(outWrite);
  if (ok) DeleteProcThreadAttributeList(list);
  if (!ok) {
    CloseHandle(inWrite);
    CloseHandle(outRead);
    return nullptr;
  }
  auto i = std::make_unique<Impl>();
  i->process = pi.hProcess, i->in = inWrite, i->out = outRead;
  // Ending this one ends what it started in turn (design-studio-cli.exe starts design-studio.exe).
  i->job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
  limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (i->job) {
    SetInformationJobObject(i->job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    AssignProcessToJobObject(i->job, pi.hProcess);
  }
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  return std::unique_ptr<Child>(new Child(std::move(i)));
}

bool Child::send(const std::string& line) {
  const std::string s = line + "\n";
  std::size_t done = 0;
  while (done < s.size()) {
    DWORD n = 0;
    if (!impl_->in || !WriteFile(impl_->in, s.data() + done, DWORD(s.size() - done), &n, nullptr) || !n) return false;
    done += n;
  }
  return true;
}

bool Child::receive(std::string& line) {
  char chunk[65536];
  while (!takeLine(impl_->buffer, line)) {
    DWORD n = 0;
    if (impl_->buffer.size() > kMaxLine) return false;
    if (!ReadFile(impl_->out, chunk, sizeof chunk, &n, nullptr) || !n) {
      if (impl_->buffer.empty()) return false;
      line.swap(impl_->buffer);
      impl_->buffer.clear();
      return true;
    }
    impl_->buffer.append(chunk, n);
  }
  return true;
}

void Child::closeInput() {
  if (impl_->in) CloseHandle(impl_->in), impl_->in = nullptr;
}

int Child::wait() {
  if (WaitForSingleObject(impl_->process, INFINITE) != WAIT_OBJECT_0) return -1;
  DWORD code = 1;
  GetExitCodeProcess(impl_->process, &code);
  return int(code);
}

void Child::kill() {
  if (impl_->job) TerminateJobObject(impl_->job, 1);
  else TerminateProcess(impl_->process, 1);
}

Child::~Child() {
  closeInput();
  if (WaitForSingleObject(impl_->process, 2000) != WAIT_OBJECT_0) kill();
  CloseHandle(impl_->out);
  CloseHandle(impl_->process);
  if (impl_->job) CloseHandle(impl_->job);
}

std::string ownProgram() {
  std::wstring w(32768, L'\0');
  w.resize(GetModuleFileNameW(nullptr, w.data(), DWORD(w.size())));
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(std::size_t(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

bool launch(const std::string& program, std::string& why) {
  const std::wstring exe = wide(program);
  std::wstring line;
  quote(line, exe);
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  // No handles are passed on: the new window must not hold the AI app's connection open.
  if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
    why = "Windows error " + std::to_string(GetLastError());
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

#else

struct Child::Impl {
  pid_t pid = -1;
  int in = -1, out = -1;
  std::string buffer;
  std::mutex m;          // guards reaped and status
  bool reaped = false;
  int status = 0;
};

namespace {
std::mutex spawnMutex;  // between pipe() and FD_CLOEXEC no other child may start

bool makePipe(int fd[2]) {
  if (pipe(fd) != 0) return false;
  fcntl(fd[0], F_SETFD, FD_CLOEXEC);
  fcntl(fd[1], F_SETFD, FD_CLOEXEC);
  return true;
}
}  // namespace

std::unique_ptr<Child> Child::start(const std::string& program, const std::vector<std::string>& args, std::string& why, bool mergeErrors) {
  static std::once_flag quiet;
  std::call_once(quiet, [] { std::signal(SIGPIPE, SIG_IGN); });  // writing to a child that ended is an answer, not a crash
  std::lock_guard g(spawnMutex);
  int in[2], out[2];
  if (!makePipe(in)) {
    why = std::strerror(errno);
    return nullptr;
  }
  if (!makePipe(out)) {
    why = std::strerror(errno);
    close(in[0]), close(in[1]);
    return nullptr;
  }
  posix_spawn_file_actions_t act;
  posix_spawn_file_actions_init(&act);
  posix_spawn_file_actions_adddup2(&act, in[0], 0);
  posix_spawn_file_actions_adddup2(&act, out[1], 1);
  if (mergeErrors) posix_spawn_file_actions_adddup2(&act, out[1], 2);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  sigset_t reset;
  sigemptyset(&reset);
  sigaddset(&reset, SIGPIPE);
  posix_spawnattr_setsigdefault(&attr, &reset);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF);
  std::vector<std::string> all{program};
  all.insert(all.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (auto& a : all) argv.push_back(a.data());
  argv.push_back(nullptr);
  pid_t pid = -1;
  const int rc = posix_spawn(&pid, program.c_str(), &act, &attr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&act);
  posix_spawnattr_destroy(&attr);
  close(in[0]), close(out[1]);
  if (rc != 0) {
    why = std::strerror(rc);
    close(in[1]), close(out[0]);
    return nullptr;
  }
  auto i = std::make_unique<Impl>();
  i->pid = pid, i->in = in[1], i->out = out[0];
  return std::unique_ptr<Child>(new Child(std::move(i)));
}

bool Child::send(const std::string& line) {
  const std::string s = line + "\n";
  std::size_t done = 0;
  while (done < s.size()) {
    if (impl_->in < 0) return false;
    const auto n = write(impl_->in, s.data() + done, s.size() - done);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    done += std::size_t(n);
  }
  return true;
}

bool Child::receive(std::string& line) {
  char chunk[65536];
  while (!takeLine(impl_->buffer, line)) {
    if (impl_->buffer.size() > kMaxLine) return false;
    const auto n = read(impl_->out, chunk, sizeof chunk);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) {
      if (impl_->buffer.empty()) return false;
      line.swap(impl_->buffer);
      impl_->buffer.clear();
      return true;
    }
    impl_->buffer.append(chunk, std::size_t(n));
  }
  return true;
}

void Child::closeInput() {
  if (impl_->in >= 0) close(impl_->in), impl_->in = -1;
}

int Child::wait() {
  {
    std::lock_guard g(impl_->m);
    if (impl_->reaped) return WIFEXITED(impl_->status) ? WEXITSTATUS(impl_->status) : -1;
  }
  // Waits without taking the child away, so that kill() from another thread cannot hit a new process.
  siginfo_t info{};
  while (waitid(P_PID, id_t(impl_->pid), &info, WEXITED | WNOWAIT) != 0 && errno == EINTR) {}
  std::lock_guard g(impl_->m);
  if (!impl_->reaped) {
    while (waitpid(impl_->pid, &impl_->status, 0) < 0 && errno == EINTR) {}
    impl_->reaped = true;
  }
  return WIFEXITED(impl_->status) ? WEXITSTATUS(impl_->status) : -1;
}

void Child::kill() {
  std::lock_guard g(impl_->m);
  if (!impl_->reaped) ::kill(impl_->pid, SIGKILL);
}

Child::~Child() {
  closeInput();
  for (int i = 0; i < 200; ++i) {
    std::lock_guard g(impl_->m);
    if (impl_->reaped) break;
    if (waitpid(impl_->pid, &impl_->status, WNOHANG) == impl_->pid) {
      impl_->reaped = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  kill();
  wait();
  if (impl_->out >= 0) close(impl_->out);
}

std::string ownProgram() {
  char b[4096];
#if defined(__APPLE__)
  std::uint32_t n = sizeof b;
  return _NSGetExecutablePath(b, &n) == 0 ? std::string(b) : std::string();
#else
  const auto n = readlink("/proc/self/exe", b, sizeof b);
  return n > 0 ? std::string(b, std::size_t(n)) : std::string();
#endif
}

bool launch(const std::string& program, std::string& why) {
  std::string p = program;
  char* argv[] = {p.data(), nullptr};
  posix_spawn_file_actions_t act;
  posix_spawn_file_actions_init(&act);
  // The new window must not write into the AI app's connection.
  posix_spawn_file_actions_addopen(&act, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&act, 1, "/dev/null", O_WRONLY, 0);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setpgroup(&attr, 0);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
  pid_t pid = -1;
  const int rc = posix_spawn(&pid, program.c_str(), &act, &attr, argv, environ);
  posix_spawn_file_actions_destroy(&act);
  posix_spawnattr_destroy(&attr);
  if (rc != 0) why = std::strerror(rc);
  return rc == 0;
}

#endif

Child::Child(std::unique_ptr<Impl> i) : impl_(std::move(i)) {}

}  // namespace ak::proc
