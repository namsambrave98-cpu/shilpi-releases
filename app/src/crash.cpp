#include "crash.hpp"

#include <akriti/trace.hpp>
#include <akriti/version.hpp>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

namespace ak::app {
namespace {

std::function<void()> gKeep;
std::atomic<bool> gFaulted{false};

#if defined(_WIN32)
// On a thread of its own, with a whole stack: the faulting one may have none left.
DWORD WINAPI keepOnThread(LPVOID) {
  try {
    if (gKeep) gKeep();
  } catch (...) {
  }
  return 0;
}

[[noreturn]] void fault(const char* what) {
  if (gFaulted.exchange(true)) Sleep(INFINITE);  // the first fault ends the program
  trace::note(std::string("fault: ") + what);
  if (HANDLE t = CreateThread(nullptr, 0, keepOnThread, nullptr, 0, nullptr)) WaitForSingleObject(t, 20000);  // not for ever
  MessageBoxW(nullptr,
              L"" AK_APP_NAME " met a fault and has to close.\n\nStart it again. If you had unsaved work, type Autosave Recover (RECOVER in a 2D drawing).",
              L"" AK_APP_NAME, MB_ICONERROR | MB_TASKMODAL | MB_SETFOREGROUND);
  TerminateProcess(GetCurrentProcess(), 3);
  std::abort();
}

LONG WINAPI onException(EXCEPTION_POINTERS* p) {
  char code[32];
  std::snprintf(code, sizeof code, "exception 0x%08lx", p->ExceptionRecord->ExceptionCode);
  fault(code);
}
#else
void onSignal(int sig) {
  std::signal(sig, SIG_DFL);
  if (!gFaulted.exchange(true)) {
    alarm(20);  // a copy that hangs must not keep the program standing
    try {
      trace::note("fault: signal " + std::to_string(sig));
      if (gKeep) gKeep();
    } catch (...) {
    }
  }
  std::raise(sig);
}
#endif

}  // namespace

void installCrashGuard(std::function<void()> keep) {
  gKeep = std::move(keep);
#if defined(_WIN32)
  ULONG room = 64 * 1024;
  SetThreadStackGuarantee(&room);
  SetUnhandledExceptionFilter(onException);
  std::set_terminate([] { fault("an error nothing caught"); });
  std::signal(SIGABRT, [](int) { fault("abort"); });
#else
  for (int s : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT}) std::signal(s, onSignal);
#endif
}

bool startAgain(const std::vector<std::string>& arguments) {
#if defined(_WIN32)
  wchar_t self[32768];
  if (!GetModuleFileNameW(nullptr, self, 32768)) return false;
  std::wstring line = L"\"" + std::wstring(self) + L"\"";
  for (const auto& a : arguments) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, a.c_str(), -1, nullptr, 0);
    std::wstring w(std::size_t(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, a.c_str(), -1, w.data(), n);
    line += L" \"" + w + L"\"";
  }
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
#else
#if defined(__APPLE__)
  char self[4096];
  std::uint32_t size = sizeof self;
  if (_NSGetExecutablePath(self, &size) != 0) return false;
#else
  const char* self = "/proc/self/exe";
#endif
  if (access(self, X_OK) != 0) return false;
  std::vector<std::string> all{self};
  all.insert(all.end(), arguments.begin(), arguments.end());
  std::vector<char*> argv;
  for (auto& a : all) argv.push_back(a.data());
  argv.push_back(nullptr);
  const pid_t child = fork();
  if (child == 0) {
    execv(argv[0], argv.data());
    _exit(127);
  }
  return child > 0;
#endif
}

}  // namespace ak::app
