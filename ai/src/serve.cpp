#include <akriti/shape.hpp>
#include <akriti/ai/serve.hpp>

#include <akriti/ai/mcp.hpp>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <istream>
#include <ostream>

namespace ak::ai {

namespace fs = std::filesystem;

namespace {

fs::path real(const std::string& s, std::error_code& ec) {
  return fs::weakly_canonical(fs::path(std::u8string(s.begin(), s.end())), ec);
}

bool samePart(const fs::path& a, const fs::path& b) {
#if defined(_WIN32)
  const std::wstring x = a.wstring(), y = b.wstring();
  return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [](wchar_t p, wchar_t q) { return std::towlower(p) == std::towlower(q); });
#else
  return a == b;
#endif
}

}  // namespace

bool insideFolders(const std::string& path, const std::vector<std::string>& folders) {
  std::error_code ec;
  const fs::path p = real(path, ec);
  if (ec || !p.is_absolute()) return false;
  for (auto& f : folders) {
    if (f.empty()) continue;
    std::error_code bad;
    fs::path root = real(f, bad);
    if (bad || !root.is_absolute()) continue;
    if (!root.has_filename()) root = root.parent_path();   // a closing slash
    auto at = p.begin();
    bool in = true;
    for (const auto& part : root) {
      if (part.empty()) continue;
      if (at == p.end() || !samePart(*at, part)) {
        in = false;
        break;
      }
      ++at;
    }
    if (in && at != p.end()) return true;
  }
  return false;
}

json serveCall(ToolBox& box, const ServeOptions& o, const std::string& tool, const json& args, const Caller& caller) {
  std::vector<std::string> approved;
  try {
    // A script stops at the first file it was not given; with the yes it runs again from the start.
    for (int round = 0; round < 24; ++round) {
      try {
        return box.call(tool, args, caller, approved, o.mayChange).toMcp();
      } catch (const NeedFiles& need) {
        for (auto& u : need.uses) {
          std::vector<std::string> paths{u.path};
          paths.insert(paths.end(), u.also.begin(), u.also.end());
          for (auto& p : paths)
            if (!o.everywhere && !insideFolders(p, o.folders))
              return errorResult(plainText(p, 260) +
                                 (o.folders.empty() ? " cannot be used: no folder is set for work without a window. The person adds one in " AK_APP_NAME ", Tools > Connect AI apps; then open a new slot"
                                                    : " is outside the folders the person allowed for files. They can add one in " AK_APP_NAME ", Tools > Connect AI apps; then open a new slot"));
          FileUse one = u;
          one.also.clear();
          for (auto& p : paths) one.path = p, approved.push_back(one.key());
        }
      }
    }
    return errorResult("This script uses too many files at once");
  } catch (const std::exception& e) {
    return errorResult(e.what());
  }
}

void serve(Host& host, const ServeOptions& o, std::istream& in, std::ostream& out) {
  ToolBox box(host);
  for (std::string l; std::getline(in, l);) {
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (l.empty()) continue;
    const json m = json::parse(l, nullptr, false);
    const bool call = m.is_object() && m.value("type", json()) == "call" && m.contains("id") && m.contains("tool") && m["tool"].is_string();
    if (!call) continue;   // "cancel": calls are answered in turn, so there is nothing to stop
    Caller c;
    if (m.contains("client") && m["client"].is_object() && m["client"].contains("name") && m["client"]["name"].is_string())
      if (const auto n = m["client"]["name"].get<std::string>(); !n.empty()) c.name = plainText(n, 60);
    const json args = m.contains("args") && m["args"].is_object() ? m["args"] : json::object();
    const json r = serveCall(box, o, m["tool"].get<std::string>(), args, c);
    out << json{{"id", m["id"]}, {"result", r}}.dump(-1, ' ', false, json::error_handler_t::replace) << "\n" << std::flush;
    Shape::rest();  // between two calls nothing refers to a shape
  }
}

}  // namespace ak::ai
