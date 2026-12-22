#include <akriti/ai/http.hpp>

#include <algorithm>
#include <cctype>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <condition_variable>
#include <mutex>
#include <thread>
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
  HINTERNET s = WinHttpOpen(L"Akriti", isThisComputer(q.url) ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) return r.error = reason(GetLastError()), r;
  WinHttpSetTimeouts(s, 15000, 15000, 60000, 600000);
  HINTERNET c = WinHttpConnect(s, host, u.nPort, 0);
  HINTERNET h = c ? WinHttpOpenRequest(c, q.body.empty() ? L"GET" : L"POST", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       secure ? WINHTTP_FLAG_SECURE : 0) : nullptr;
  std::mutex m;
  std::condition_variable cv;
  bool done = false;
  std::thread guard;
  auto fail = [&] {
    r.status = 0;
    r.body.clear();
    r.error = stop ? "stopped" : reason(GetLastError());
  };
  if (!h) {
    fail();
  } else {
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(h, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
    DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    WinHttpSetOption(h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off);
    std::wstring headers;
    for (auto& [k, v] : q.headers) headers += wide(k + ": " + v + "\r\n");
    // Closing the request makes a waiting call return; that is how Stop works.
    std::atomic<bool> closed{false};
    guard = std::thread([&] {
      std::unique_lock l(m);
      while (!cv.wait_for(l, std::chrono::milliseconds(200), [&] { return done; }))
        if (stop) {
          closed = true;
          WinHttpCloseHandle(h);
          return;
        }
    });
    bool ok = WinHttpSendRequest(h, headers.c_str(), DWORD(-1), q.body.empty() ? nullptr : const_cast<char*>(q.body.data()), DWORD(q.body.size()),
                                 DWORD(q.body.size()), 0) && WinHttpReceiveResponse(h, nullptr);
    DWORD status = 0, n = sizeof status;
    ok = ok && WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &n, nullptr);
    std::vector<char> buf(65536);
    while (ok) {
      DWORD got = 0;
      ok = WinHttpReadData(h, buf.data(), DWORD(buf.size()), &got);
      if (!ok || got == 0) break;
      r.body.append(buf.data(), got);
      if (r.body.size() > (128u << 20)) ok = false;
    }
    if (ok && !stop) r.status = int(status);
    else fail();
    {
      std::lock_guard l(m);
      done = true;
    }
    cv.notify_all();
    guard.join();
    if (!closed) WinHttpCloseHandle(h);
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
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, +[](char* p, std::size_t a, std::size_t b, void* to) -> std::size_t {
    auto* s = static_cast<std::string*>(to);
    if (s->size() > (128u << 20)) return 0;
    s->append(p, a * b);
    return a * b;
  });
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body);
  curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION,
                   +[](void* s, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int { return *static_cast<const std::atomic<bool>*>(s) ? 1 : 0; });
  curl_easy_setopt(c, CURLOPT_XFERINFODATA, &stop);
  CURLcode e = curl_easy_perform(c);
  if (e == CURLE_OK) {
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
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
HttpReply httpSend(const HttpRequest&, const std::atomic<bool>&) { return {0, "", "this build of Akriti has no network support"}; }

#endif

}  // namespace ak::ai
