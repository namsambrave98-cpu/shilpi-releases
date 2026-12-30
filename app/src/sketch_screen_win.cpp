#include "sketch_screen.hpp"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <WebView2.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <map>
#include <functional>
#include <type_traits>

namespace ak::app {
namespace {

// The page is served from the installed folder under this name, so its storage stays the same
// wherever the program is put.
constexpr const wchar_t* kHost = L"sketch.shilpi.test";
constexpr const wchar_t* kStart = L"https://sketch.shilpi.test/index.html";

std::wstring wide(const std::string& s) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(std::size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}

std::string narrow(const wchar_t* w) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(std::size_t(n > 0 ? n - 1 : 0), '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  return s;
}

std::string base64(const std::vector<std::uint8_t>& in) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < in.size(); i += 3) {
    const std::uint32_t a = in[i], b = i + 1 < in.size() ? in[i + 1] : 0, c = i + 2 < in.size() ? in[i + 2] : 0, v = a << 16 | b << 8 | c;
    out += t[v >> 18 & 63];
    out += t[v >> 12 & 63];
    out += i + 1 < in.size() ? t[v >> 6 & 63] : '=';
    out += i + 2 < in.size() ? t[v & 63] : '=';
  }
  return out;
}

// One small object for each thing the web view calls back about.
template <class I, class... A>
class Handler final : public I {
 public:
  Handler(const IID& iid, std::function<HRESULT(A...)> f) : iid_(iid), f_(std::move(f)) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    if (!out) return E_POINTER;
    if (IsEqualIID(id, IID_IUnknown) || IsEqualIID(id, iid_)) {
      *out = static_cast<I*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(InterlockedIncrement(&refs_)); }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG n = InterlockedDecrement(&refs_);
    if (!n) delete this;
    return ULONG(n);
  }
  HRESULT STDMETHODCALLTYPE Invoke(A... a) override { return f_(a...); }

 private:
  LONG refs_ = 1;
  IID iid_;
  std::function<HRESULT(A...)> f_;
};

// Hands a new handler to `use`, which keeps its own reference.
template <class I, class... A, class Use>
void with(const IID& iid, std::type_identity_t<std::function<HRESULT(A...)>> f, Use&& use) {
  auto* h = new Handler<I, A...>(iid, std::move(f));
  use(h);
  h->Release();
}

}  // namespace

struct SketchScreen::Web {
  SketchScreen& owner;
  HWND window;
  HMODULE loader = nullptr;
  ICoreWebView2Controller* controller = nullptr;
  ICoreWebView2* view = nullptr;
  bool failed = false, ready = false, visible = false, focusDue = false;
  bool wanted = false;  // the Sketch screen is the one in front; the view is made a moment after it is asked for
  RECT want{0, 0, 0, 0}, have{-1, -1, -1, -1};
  POINT origin{0, 0};
  std::vector<std::string> queued;
  std::map<int, std::string> answers;
  int asked = 0;

  Web(SketchScreen& o, HWND w) : owner(o), window(w) {}

  void fail(const std::string& why) {
    failed = true;
    owner.trouble_ = why;
    close();
  }
  void close() {
    if (view) view->Release(), view = nullptr;
    if (controller) controller->Close(), controller->Release(), controller = nullptr;
    ready = visible = false;
    have = {-1, -1, -1, -1};
  }

  void start() {
    std::error_code ec;
    if (!std::filesystem::exists(owner.page_ / "index.html", ec)) return fail("The sketch page is missing from the program's folder.");
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return fail("Windows would not start the web view here.");
    loader = LoadLibraryW(L"WebView2Loader.dll");
    using Create = HRESULT(STDAPICALLTYPE*)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
    Create create = nullptr;
    if (loader) {
      const FARPROC f = GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions");
      std::memcpy(&create, &f, sizeof create);
    }
    if (!create) return fail("WebView2Loader.dll is missing from the program's folder.");
    // Without this, painting the rest of the window could cover the web view.
    SetWindowLongPtrW(window, GWL_STYLE, GetWindowLongPtrW(window, GWL_STYLE) | WS_CLIPCHILDREN);
    std::filesystem::create_directories(owner.data_, ec);
    HRESULT asked = E_FAIL;
    with<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*>(
        IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
        [this](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
          if (FAILED(hr) || !env) return fail("The Microsoft Edge WebView2 runtime could not be started."), S_OK;
          with<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*>(
              IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
              [this](HRESULT made, ICoreWebView2Controller* c) -> HRESULT {
                if (FAILED(made) || !c) return fail("The web view could not be opened in the window."), S_OK;
                c->AddRef();
                controller = c;
                opened();
                return S_OK;
              },
              [&](auto* h) { if (FAILED(env->CreateCoreWebView2Controller(window, h))) fail("The web view could not be opened in the window."); });
          return S_OK;
        },
        [&](auto* h) { asked = create(nullptr, owner.data_.wstring().c_str(), nullptr, h); });
    if (FAILED(asked)) fail("This computer has no Microsoft Edge WebView2 runtime. It comes with Windows 11 and with Microsoft Edge.");
  }

  void opened() {
    if (FAILED(controller->get_CoreWebView2(&view)) || !view) return fail("The web view could not be opened in the window.");
    ICoreWebView2Settings* s = nullptr;
    if (SUCCEEDED(view->get_Settings(&s)) && s) {
      s->put_AreDefaultContextMenusEnabled(FALSE);
      s->put_AreDevToolsEnabled(FALSE);
      s->put_IsZoomControlEnabled(FALSE);
      s->put_IsStatusBarEnabled(FALSE);
      // Two fingers and the pen belong to the drawing, not to the web view.
      ICoreWebView2Settings3* s3 = nullptr;
      if (SUCCEEDED(s->QueryInterface(IID_ICoreWebView2Settings3, reinterpret_cast<void**>(&s3)))) s3->put_AreBrowserAcceleratorKeysEnabled(FALSE), s3->Release();
      ICoreWebView2Settings5* s5 = nullptr;
      if (SUCCEEDED(s->QueryInterface(IID_ICoreWebView2Settings5, reinterpret_cast<void**>(&s5)))) s5->put_IsPinchZoomEnabled(FALSE), s5->Release();
      ICoreWebView2Settings6* s6 = nullptr;
      if (SUCCEEDED(s->QueryInterface(IID_ICoreWebView2Settings6, reinterpret_cast<void**>(&s6)))) s6->put_IsSwipeNavigationEnabled(FALSE), s6->Release();
      s->Release();
    }
    ICoreWebView2_3* v3 = nullptr;
    if (FAILED(view->QueryInterface(IID_ICoreWebView2_3, reinterpret_cast<void**>(&v3))) || !v3) return fail("The Microsoft Edge WebView2 runtime on this computer is too old.");
    v3->SetVirtualHostNameToFolderMapping(kHost, owner.page_.wstring().c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
    v3->Release();
    EventRegistrationToken token{};
    with<ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*>(
        IID_ICoreWebView2WebMessageReceivedEventHandler,
        [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
          LPWSTR text = nullptr;
          if (SUCCEEDED(args->TryGetWebMessageAsString(&text)) && text) {
            if (std::wstring(text) == L"ready") ready = true, flush();
            else if (text[0] == L'{') {
              const std::string m = narrow(text);
              const auto j = nlohmann::json::parse(m, nullptr, false);
              if (j.is_object() && j.value("type", "") == "ai" && j.contains("id") && j["id"].is_number_integer()) answers[j["id"].get<int>()] = m;
            }
            CoTaskMemFree(text);
          }
          return S_OK;
        },
        [&](auto* h) { view->add_WebMessageReceived(h, &token); });
    // The page stays on its own files; nothing opens other windows.
    with<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*>(
        IID_ICoreWebView2NavigationStartingEventHandler,
        [this](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
          LPWSTR uri = nullptr;
          if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
            const std::wstring u = uri;
            const bool own = u.rfind(L"https://sketch.shilpi.test/", 0) == 0 || u.rfind(L"blob:https://sketch.shilpi.test/", 0) == 0;
            if (!own) args->put_Cancel(TRUE);
            else ready = false;
            CoTaskMemFree(uri);
          }
          return S_OK;
        },
        [&](auto* h) { view->add_NavigationStarting(h, &token); });
    with<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs*>(
        IID_ICoreWebView2NewWindowRequestedEventHandler,
        [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT { return args->put_Handled(TRUE); },
        [&](auto* h) { view->add_NewWindowRequested(h, &token); });
    controller->put_IsVisible(FALSE);
    if (!wanted) {   // asked for by an AI, or to take a picture: as large as it will be when it is shown
      RECT all{};
      GetClientRect(window, &all);
      controller->put_Bounds(all), have = all;
    }
    view->Navigate(kStart);
    focusDue = true;
    if (wanted) place();
  }

  void place() {
    if (!controller) return;
    POINT at{0, 0};
    ClientToScreen(window, &at);
    if (at.x != origin.x || at.y != origin.y) origin = at, controller->NotifyParentWindowPositionChanged();
    if (!EqualRect(&want, &have)) controller->put_Bounds(want), have = want;
    if (!visible) controller->put_IsVisible(TRUE), visible = true;
    if (focusDue) controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC), focusDue = false;
  }

  void flush() {
    if (!view || !ready) return;
    for (auto& m : queued) view->PostWebMessageAsJson(wide(m).c_str());
    queued.clear();
  }
};

SketchScreen::SketchScreen(void* window, std::filesystem::path page, std::filesystem::path data)
    : page_(std::move(page)), data_(std::move(data)), window_(window) {}

SketchScreen::~SketchScreen() {
  if (web_) web_->close();
}

void SketchScreen::show(int x, int y, int w, int h) {
  if (!web_) {
    web_ = std::make_unique<Web>(*this, static_cast<HWND>(window_));
    web_->want = {x, y, x + w, y + h};
    web_->wanted = true;
    web_->start();
    return;
  }
  web_->want = {x, y, x + w, y + h};
  web_->wanted = true;
  if (!web_->visible && web_->controller) web_->focusDue = true;
  web_->place();
}

void SketchScreen::hide() {
  if (web_) web_->wanted = false;
  if (!web_ || !web_->controller || !web_->visible) return;
  web_->controller->put_IsVisible(FALSE);
  web_->visible = false;
  SetFocus(web_->window);
}

// A hidden page saves what it has not saved yet; give it a moment before the program goes.
void SketchScreen::finish() {
  if (!web_ || !web_->controller) return;
  hide();
  const ULONGLONG until = GetTickCount64() + 400;
  for (ULONGLONG now = GetTickCount64(); now < until; now = GetTickCount64()) {
    MsgWaitForMultipleObjects(0, nullptr, FALSE, DWORD(until - now), QS_ALLINPUT);
    for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) TranslateMessage(&m), DispatchMessageW(&m);
  }
  web_->close();
}

void SketchScreen::send(const std::string& name, const std::vector<std::uint8_t>& png) {
  if (!web_) {
    web_ = std::make_unique<Web>(*this, static_cast<HWND>(window_));
    web_->start();
  }
  if (web_->failed) return;
  nlohmann::json m{{"type", "view"}, {"name", name}, {"png", "data:image/png;base64," + base64(png)}};
  web_->queued.push_back(m.dump());
  web_->flush();
}

bool SketchScreen::ask(const std::string& op, const std::string& argsJson, std::string& answer) {
  if (!web_) {
    web_ = std::make_unique<Web>(*this, static_cast<HWND>(window_));
    web_->start();
  }
  Web& w = *web_;
  // The web view answers through this thread's messages. Input meant for the window waits in its queue as usual.
  auto until = [&](auto there, double seconds) {
    const ULONGLONG end = GetTickCount64() + ULONGLONG(seconds * 1000);
    while (!w.failed && !there()) {
      const ULONGLONG now = GetTickCount64();
      if (now >= end) return false;
      MsgWaitForMultipleObjects(0, nullptr, FALSE, DWORD(std::min<ULONGLONG>(end - now, 50)), QS_ALLINPUT);
      for (MSG m; !there() && PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) TranslateMessage(&m), DispatchMessageW(&m);
    }
    return !w.failed;
  };
  if (!until([&] { return w.ready; }, 30)) return answer = w.failed ? trouble_ : "the page did not start in time", false;
  const int id = ++w.asked;
  const std::string m = "{\"type\":\"ai\",\"id\":" + std::to_string(id) + ",\"op\":" + nlohmann::json(op).dump() + ",\"args\":" + argsJson + "}";
  if (FAILED(w.view->PostWebMessageAsJson(wide(m).c_str()))) return answer = "the page could not be reached", false;
  if (!until([&] { return w.answers.count(id) > 0; }, 25)) return answer = w.failed ? trouble_ : "the page did not answer in time", false;
  answer = std::move(w.answers[id]);
  w.answers.clear();
  return true;
}

bool SketchScreen::inWindow() const { return !web_ || !web_->failed; }

bool SketchScreen::openOutside() const {
  const auto index = (page_ / "index.html").wstring();
  return reinterpret_cast<std::intptr_t>(ShellExecuteW(static_cast<HWND>(window_), L"open", index.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

}  // namespace ak::app
