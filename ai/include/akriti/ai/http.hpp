// One HTTPS request at a time, through what the system offers: WinHTTP on Windows,
// libcurl elsewhere. Certificates are always checked and redirects are never followed,
// so a key goes only to the address it was entered for.
#pragma once

#include <atomic>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace ak::ai {

struct HttpRequest {
  std::string url;
  std::string body;  // empty: GET
  std::vector<std::pair<std::string, std::string>> headers;
  std::size_t most = 128u << 20;  // the longest answer taken
};
struct HttpReply {
  int status = 0;     // 0: no answer; error says why
  std::string body, error;
  std::string location;  // where a 3xx answer points; redirects are never followed here
};

// Blocks; call it on a background thread. Setting `stop` gives up within a second.
HttpReply httpSend(const HttpRequest& r, const std::atomic<bool>& stop);
bool httpAvailable();

// Only https, or plain http to this very computer.
bool addressAllowed(const std::string& url, std::string* why = nullptr);
bool isThisComputer(const std::string& url);

}  // namespace ak::ai
