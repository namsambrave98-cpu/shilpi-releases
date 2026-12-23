#include <akriti/ai/pipe.hpp>

#include <algorithm>
#include <cctype>
#include <vector>

namespace ak::pipe {

std::string programName(const std::string& path) {
  auto slash = path.find_last_of("/\\");
  std::string n = slash == std::string::npos ? path : path.substr(slash + 1);
  if (n.size() > 4) {
    std::string e = n.substr(n.size() - 4);
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (e == ".exe") n.resize(n.size() - 4);
  }
  return n;
}

namespace {
bool versionLike(const std::string& s) {
  return !s.empty() && std::isdigit((unsigned char)s[0]) && s.find('.') != std::string::npos &&
         std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-'; });
}
}  // namespace

std::string programKey(const std::string& path) {
  std::vector<std::string> parts;
  std::string cur;
  for (char c : path) {
    if (c == '/' || c == '\\') parts.push_back(cur), cur.clear();
    else cur += c;
  }
  parts.push_back(cur);
  bool windows = path.find('\\') != std::string::npos || (path.size() > 1 && path[1] == ':');
  std::string out;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    std::string p = parts[i];
    if (i + 1 < parts.size()) {
      // Store apps: Claude_1.2.3.0_arm64__pzs8sxrjxfjjc -> Claude___pzs8sxrjxfjjc
      auto sep = p.find("__");
      auto u = p.find('_');
      if (sep != std::string::npos && u != std::string::npos && u < sep && versionLike(p.substr(u + 1, p.find('_', u + 1) - u - 1)))
        p = p.substr(0, u) + "_*" + p.substr(sep);
      else if (p.rfind("app-", 0) == 0 && versionLike(p.substr(4))) p = "app-*";
      else if (versionLike(p)) p = "*";
    } else if (versionLike(p)) {
      p = "*";  // Claude Code on Linux and macOS: .../claude/versions/2.1.0
    }
    if (windows) std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    out += (i ? "/" : "") + p;
  }
  return out;
}

}  // namespace ak::pipe
