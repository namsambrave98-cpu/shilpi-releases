#include "busy.hpp"

#if defined(_WIN32)
// Before OpenCASCADE's headers: some of them bring in windows.h with the window parts left out.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <akriti/trace.hpp>
#include <akriti/work.hpp>

#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#endif
#include <GLFW/glfw3.h>
#if defined(_WIN32)
#include <GLFW/glfw3native.h>
#endif

#include <imgui.h>
#include <imgui_impl_glfw.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#if defined(__APPLE__)
#include <cstdlib>
#include <pthread.h>
#endif

namespace ak::app {
namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kQuietFor = std::chrono::milliseconds(300);  // quicker work is not mentioned at all
constexpr double kForceAfter = 3;                           // seconds Esc goes unanswered before a force stop is offered

BusyHost gHost;
bool gCloseAsked = false;
bool gNoticeClicked = false;

// One thread for all of it, so that what the geometry code keeps per thread stays warm.
class Worker {
 public:
  Worker() {
#if defined(__APPLE__)
    // Threads other than the first get half a megabyte there, too little for the geometry kernel.
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16 * 1024 * 1024);
    pthread_t t;
    if (pthread_create(&t, &attr, [](void* self) -> void* { static_cast<Worker*>(self)->loop(); return nullptr; }, this) == 0) pthread_detach(t);
    else std::abort();
    pthread_attr_destroy(&attr);
#else
    std::thread([this] { loop(); }).detach();
#endif
  }
  void start(const std::function<void()>& fn) {
    std::lock_guard g(lock_);
    job_ = &fn, done_ = false;
    wake_.notify_all();
  }
  bool wait(std::chrono::milliseconds most) {
    std::unique_lock g(lock_);
    return wake_.wait_for(g, most, [this] { return done_; });
  }

 private:
  void loop() {
#if defined(_WIN32)
    ULONG room = 64 * 1024;  // so that the crash guard can still run when the stack is used up
    SetThreadStackGuarantee(&room);
#endif
    std::unique_lock g(lock_);
    for (;;) {
      wake_.wait(g, [this] { return job_ != nullptr; });
      const auto* fn = job_;
      job_ = nullptr;
      g.unlock();
      (*fn)();  // catches everything itself
      g.lock();
      done_ = true;
      wake_.notify_all();
    }
  }
  std::mutex lock_;
  std::condition_variable wake_;
  const std::function<void()>* job_ = nullptr;
  bool done_ = true;
};

Worker& worker() {
  static Worker* w = new Worker;  // never taken away: it may still be busy when the program ends
  return *w;
}

#if defined(_WIN32)
// A small window of the system's own over the last picture. It takes no focus, so Esc still
// reaches the main window.
class Notice {
 public:
  explicit Notice(GLFWwindow* owner) {
    static const wchar_t* cls = [] {
      WNDCLASSW c{};
      c.lpfnWndProc = proc;
      c.hInstance = GetModuleHandleW(nullptr);
      c.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_WAIT));
      c.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
      c.lpszClassName = L"DesignStudioBusy";
      RegisterClassW(&c);
      return c.lpszClassName;
    }();
    float scale = 1, sy = 1;
    glfwGetWindowContentScale(owner, &scale, &sy);
    const HWND parent = glfwGetWin32Window(owner);
    RECT r{};
    GetWindowRect(parent, &r);
    const int w = int(470 * scale), h = int(110 * scale);
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, cls, L"", WS_POPUP | WS_BORDER,
                            (r.left + r.right - w) / 2, (r.top + r.bottom - h) / 2, w, h, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_) return;
    font_ = CreateFontW(-int(15 * scale), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  }
  ~Notice() {
    if (hwnd_) DestroyWindow(hwnd_);
    if (font_) DeleteObject(font_);
  }
  void say(const std::string& text) {
    if (!hwnd_) return;
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring wide(std::size_t(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), n);
    if (wide == text_) return;
    text_ = std::move(wide);
    InvalidateRect(hwnd_, nullptr, TRUE);
    UpdateWindow(hwnd_);
  }

 private:
  static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<Notice*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_LBUTTONUP) gNoticeClicked = true;
    if (m == WM_PAINT && self) {
      PAINTSTRUCT p;
      HDC dc = BeginPaint(h, &p);
      RECT r;
      GetClientRect(h, &r);
      InflateRect(&r, -14, -10);
      const HGDIOBJ was = SelectObject(dc, self->font_);
      SetBkMode(dc, TRANSPARENT);
      DrawTextW(dc, self->text_.c_str(), -1, &r, DT_WORDBREAK | DT_NOPREFIX);
      SelectObject(dc, was);
      EndPaint(h, &p);
      return 0;
    }
    return DefWindowProcW(h, m, w, l);
  }
  HWND hwnd_ = nullptr;
  HFONT font_ = nullptr;
  std::wstring text_;
};
#else
class Notice {
 public:
  explicit Notice(GLFWwindow* owner) : owner_(owner) {}
  ~Notice() {
    if (gHost.title) glfwSetWindowTitle(owner_, gHost.title().c_str());
  }
  void say(const std::string& text) {
    std::string line = text;
    for (auto& c : line)
      if (c == '\n') c = ' ';
    if (line != text_) glfwSetWindowTitle(owner_, (text_ = line).c_str());
  }

 private:
  GLFWwindow* owner_;
  std::string text_;
};
#endif

// While the window only waits, clicks and keys meant for the program are dropped: they were
// aimed at a picture that is not current.
class Waiting {
 public:
  explicit Waiting(GLFWwindow* w) : window_(w), notice_(w) {
    ImGui_ImplGlfw_RestoreCallbacks(window_);
    close_ = glfwSetWindowCloseCallback(window_, [](GLFWwindow* win) {
      glfwSetWindowShouldClose(win, GLFW_FALSE);
      gCloseAsked = true;
    });
    drop_ = glfwSetDropCallback(window_, nullptr);
    glfwSetInputMode(window_, GLFW_STICKY_KEYS, GLFW_TRUE);  // a quick tap of Esc is not lost
    gCloseAsked = false, gNoticeClicked = false;
  }
  ~Waiting() {
    glfwSetInputMode(window_, GLFW_STICKY_KEYS, GLFW_FALSE);
    glfwSetWindowCloseCallback(window_, close_);
    glfwSetDropCallback(window_, drop_);
    ImGui_ImplGlfw_InstallCallbacks(window_);
    ImGuiIO& io = ImGui::GetIO();
    io.ClearEventsQueue();
    io.ClearInputKeys();
    for (int b = 0; b < 3; ++b)
      if (glfwGetMouseButton(window_, b) == GLFW_RELEASE) io.AddMouseButtonEvent(b, false);
  }
  Notice& notice() { return notice_; }

 private:
  GLFWwindow* window_;
  Notice notice_;
  GLFWwindowclosefun close_ = nullptr;
  GLFWdropfun drop_ = nullptr;
};

void run(const std::string& what, work::Job& job, work::Stop stop, const std::function<void()>& fn) {
  if (gHost.runInPlace && gHost.runInPlace()) return fn();
  const auto began = Clock::now();
  worker().start(fn);
  if (worker().wait(kQuietFor)) return;
  trace::note("working: " + what);
  bool closeAfter = false;
  {
    GLFWwindow* w = gHost.window;
    Waiting waiting(w);
    bool escWas = glfwGetKey(w, GLFW_KEY_ESCAPE) == GLFW_PRESS;  // held from before: not a press
    Clock::time_point asked{};
    while (!worker().wait(std::chrono::milliseconds(30))) {
      glfwPollEvents();
      const auto now = Clock::now();
      const bool esc = glfwGetKey(w, GLFW_KEY_ESCAPE) == GLFW_PRESS;
      const bool shift = glfwGetKey(w, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS || glfwGetKey(w, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
      const bool pressed = esc && !escWas;
      escWas = esc;
      const bool clicked = std::exchange(gNoticeClicked, false);
      const double waited = job.cancelled() ? std::chrono::duration<double>(now - asked).count() : 0;
      if (stop == work::Stop::Allowed) {
        if (pressed && shift && job.cancelled() && waited >= kForceAfter && gHost.forceStop) {
          trace::note("force stop: " + what);
          waiting.notice().say("Keeping your model and starting " AK_APP_NAME " again...");
          gHost.forceStop(what);  // only comes back when it could not
        } else if ((pressed || clicked) && !job.cancelled()) {
          trace::note("Esc: " + what);
          job.cancel();
          asked = now;
        }
      }
      const int seconds = int(std::chrono::duration<double>(now - began).count());
      std::string text = what + "  (" + std::to_string(seconds) + " s)\n";
      if (stop == work::Stop::No) text += "Please wait. This cannot be stopped part way.";
      else if (!job.cancelled()) text += "Press Esc to cancel.";
      else if (waited < kForceAfter || !gHost.forceStop) text += "Cancelling...";
      else
        text += "This step cannot be stopped part way. Wait and it is undone when it ends, or press Shift+Esc to restart " AK_APP_NAME
                " with your model as it was.";
      waiting.notice().say(text);
    }
    closeAfter = gCloseAsked;
  }
  trace::note(what + " ended after " + std::to_string(int(std::chrono::duration<double>(Clock::now() - began).count() * 1000)) + " ms");
  if (closeAfter && gHost.closeAsked) gHost.closeAsked();
}

}  // namespace

void installBusy(BusyHost host) {
  gHost = std::move(host);
  work::setRunner(run);
}

}  // namespace ak::app
