#include <akriti/ai/http.hpp>

#include <algorithm>
#include <cctype>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#elif AKRITI_HAVE_CURL
#include <curl/curl.h>
#include <mutex>
#endif

namespace ak::ai {

namespace {
std::string hostOf(const std::string& url, std::string* scheme) {
  auto s = url.find("://");
  if (s == std::string::npos) return {};
  std::string sch = url.substr(0, s);
  for (auto& c : sch) c = char(std::tolower((unsigned char)c));
  if (scheme) *scheme = sch;
  auto end = url.find_first_of("/?#\\", s + 3);
  std::string h = url.substr(s + 3, end == std::string::npos ? end : end - s - 3);
  if (h.find('@') != std::string::npos) return {};  // user:password@host hides the real host
  if (!h.empty() && h[0] == '[') return h.substr(0, h.find(']') + 1);
  h = h.substr(0, h.find(':'));
  for (auto& c : h) c = char(std::tolower((unsigned char)c));
  return h;
}
}  // namespace

bool isThisComputer(const std::string& url) {
  std::string h = hostOf(url, nullptr);
  return h == "localhost" || h == "127.0.0.1" || h == "[::1]";
}

bool addressAllowed(const std::string& url, std::string* why) {
  std::string scheme, h = hostOf(url, &scheme);
  auto no = [&](const char* w) {
    if (why) *why = w;
    return false;
  };
  if (std::any_of(url.begin(), url.end(), [](unsigned char c) { return c <= 32 || c >= 127; })) return no("The address has a space or an unusual character in it");
  if (h.empty()) return no("The address should look like https://example.com/v1");
  if (scheme == "https" || (scheme == "http" && isThisComputer(url))) return true;
  return no("Use an https address. Plain http only works for a model on this computer (http://localhost...)");
}

#if defined(_WIN32)

bool httpAvailable() { return true; }

namespace {
std::wstring wide(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(std::size_t(n), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}
std::string reason(DWORD e) {
  switch (e) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "the address was not found (is this computer online?)";
    case ERROR_WINHTTP_CANNOT_CONNECT: return "nothing answered at that address";
    case ERROR_WINHTTP_TIMEOUT: return "it took too long to answer";
    case ERROR_WINHTTP_SECURE_FAILURE: return "its security certificate could not be checked";
    case ERROR_WINHTTP_CONNECTION_ERROR: return "the connection was lost";
    default: return "Windows network error " + std::to_string(e);
  }
}
}  // namespace

namespace {
// WinHTTP in its asynchronous mode: the only one in which a waiting request can be given up cleanly.
// It holds everything WinHTTP reads or writes, and lives until both the caller and WinHTTP are done with it, so Stop never waits.
struct Call {
  HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  std::atomic<DWORD> error{0}, read{0};
  std::atomic<int> users{2};
  std::string body;
  std::vector<char> buf = std::vector<char>(65536);
  void done() {
    if (--users == 0) CloseHandle(event), delete this;
  }
};
void CALLBACK onStatus(HINTERNET, DWORD_PTR context, DWORD what, LPVOID info, DWORD length) {
  auto* c = reinterpret_cast<Call*>(context);
  if (!c) return;
  if (what == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
    c->done();
    return;
  }
  if (what == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) c->error = static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError;
  else if (what == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) c->read = length;
  else if (what != WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE && what != WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE) return;
  SetEvent(c->event);
}
}  // namespace

HttpReply httpSend(const HttpRequest& q, const std::atomic<bool>& stop) {
  HttpReply r;
  if (!addressAllowed(q.url, &r.error)) return r;
  URL_COMPONENTS u{};
  u.dwStructSize = sizeof u;
  wchar_t host[512], path[4096];
  u.lpszHostName = host, u.dwHostNameLength = 512;
  u.lpszUrlPath = path, u.dwUrlPathLength = 4096;
  std::wstring url = wide(q.url);
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return r.error = "the address could not be read", r;
  const bool secure = u.nScheme == INTERNET_SCHEME_HTTPS;
  HINTERNET s = WinHttpOpen(L"" AK_APP_NAME, isThisComputer(q.url) ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
  if (!s) return r.error = reason(GetLastError()), r;
  WinHttpSetTimeouts(s, 15000, 15000, 60000, 600000);
  HINTERNET c = WinHttpConnect(s, host, u.nPort, 0);
  HINTERNET h = c ? WinHttpOpenRequest(c, q.body.empty() ? L"GET" : L"POST", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       secure ? WINHTTP_FLAG_SECURE : 0) : nullptr;
  if (!h) {
    r.error = reason(GetLastError());
  } else {
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(h, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
    DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    WinHttpSetOption(h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off);
    std::wstring headers;
    for (auto& [k, v] : q.headers) headers += wide(k + ": " + v + "\r\n");
    Call& call = *new Call;
    call.body = q.body;
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&call);
    WinHttpSetOption(h, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof context);
    WinHttpSetStatusCallback(h, onStatus, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0);
    // Wait for the step just begun; false when it failed or the person pressed Stop.
    auto step = [&](BOOL begun) {
      if (!begun) {
        r.error = reason(GetLastError());
        return false;
      }
      while (WaitForSingleObject(call.event, 100) == WAIT_TIMEOUT)
        if (stop) {
          r.error = "stopped";
          return false;
        }
      if (call.error) r.error = reason(call.error);
      return call.error == 0;
    };
    bool ok = step(WinHttpSendRequest(h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : DWORD(-1),
                                      call.body.empty() ? nullptr : call.body.data(), DWORD(call.body.size()), DWORD(call.body.size()), context)) &&
              step(WinHttpReceiveResponse(h, nullptr));
    DWORD status = 0, n = sizeof status;
    if (ok && !WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &n, nullptr))
      r.error = reason(GetLastError()), ok = false;
    if (ok && status >= 300 && status < 400) {
      wchar_t to[4096];
      DWORD bytes = sizeof to;
      if (WinHttpQueryHeaders(h, WINHTTP_QUERY_LOCATION, nullptr, to, &bytes, nullptr)) {
        const int len = int(bytes / sizeof(wchar_t));
        const int m = WideCharToMultiByte(CP_UTF8, 0, to, len, nullptr, 0, nullptr, nullptr);
        r.location.assign(std::size_t(m), 0);
        WideCharToMultiByte(CP_UTF8, 0, to, len, r.location.data(), m, nullptr, nullptr);
      }
    }
    while (ok) {
      ok = step(WinHttpReadData(h, call.buf.data(), DWORD(call.buf.size()), nullptr));
      if (!ok || call.read == 0) break;
      r.body.append(call.buf.data(), call.read);
      if (r.body.size() > q.most) r.error = "the answer was too long", ok = false;
    }
    WinHttpCloseHandle(h);  // its last word to onStatus drops WinHTTP's share of the call
    call.done();
    if (ok) r.status = int(status);
    else r.body.clear();
  }
  if (c) WinHttpCloseHandle(c);
  WinHttpCloseHandle(s);
  return r;
}

#elif AKRITI_HAVE_CURL

bool httpAvailable() { return true; }

HttpReply httpSend(const HttpRequest& q, const std::atomic<bool>& stop) {
  static std::once_flag once;
  std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
  HttpReply r;
  if (!addressAllowed(q.url, &r.error)) return r;
  CURL* c = curl_easy_init();
  if (!c) return r.error = "the network library did not start", r;
  curl_slist* h = nullptr;
  for (auto& [k, v] : q.headers) h = curl_slist_append(h, (k + ": " + v).c_str());
  h = curl_slist_append(h, "Expect:");
  curl_easy_setopt(c, CURLOPT_URL, q.url.c_str());
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, 600L);
  if (isThisComputer(q.url)) curl_easy_setopt(c, CURLOPT_PROXY, "");
  if (!q.body.empty()) {
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, q.body.data());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, curl_off_t(q.body.size()));
  }
  struct Sink {
    std::string* body;
    std::size_t most;
  } sink{&r.body, q.most};
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, +[](char* p, std::size_t a, std::size_t b, void* to) -> std::size_t {
    auto* s = static_cast<Sink*>(to);
    if (s->body->size() > s->most) return 0;
    s->body->append(p, a * b);
    return a * b;
  });
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION,
                   +[](void* s, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int { return *static_cast<const std::atomic<bool>*>(s) ? 1 : 0; });
  curl_easy_setopt(c, CURLOPT_XFERINFODATA, &stop);
  CURLcode e = curl_easy_perform(c);
  if (e == CURLE_OK) {
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    char* to = nullptr;
    if (curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &to) == CURLE_OK && to) r.location = to;
    r.status = int(status);
  } else {
    r.body.clear();
    r.error = stop ? "stopped"
              : e == CURLE_COULDNT_CONNECT ? "nothing answered at that address"
              : e == CURLE_COULDNT_RESOLVE_HOST ? "the address was not found (is this computer online?)"
                                           : curl_easy_strerror(e);
  }
  curl_slist_free_all(h);
  curl_easy_cleanup(c);
  return r;
}

#else

bool httpAvailable() { return false; }
HttpReply httpSend(const HttpRequest&, const std::atomic<bool>&) { return {0, "", "this build of " AK_APP_NAME " has no network support"}; }

#endif

}  // namespace ak::ai
