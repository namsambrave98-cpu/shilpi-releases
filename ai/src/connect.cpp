#include <akriti/ai/connect.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

namespace ak::ai {

namespace fs = std::filesystem;
using ordered = nlohmann::ordered_json;   // other people's settings keep their order

namespace {

constexpr const char* kName = AK_APP_SLUG;
constexpr const char* kOldNames[] = {"shilpi", "akriti"};   // the program's names before the renames

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string utf8(const fs::path& p) {
  const auto s = p.u8string();
  return {s.begin(), s.end()};
}

std::string variable(const char* name) {
#if defined(_WIN32)
  const std::string n = name;
  wchar_t buf[4096];
  const DWORD got = GetEnvironmentVariableW(std::wstring(n.begin(), n.end()).c_str(), buf, 4096);
  return got && got < 4096 ? utf8(fs::path(buf)) : std::string();
#else
  const char* v = std::getenv(name);
  return v ? v : "";
#endif
}

bool isFolder(const fs::path& p) {
  std::error_code ec;
  return !p.empty() && fs::is_directory(p, ec);
}
bool isFile(const fs::path& p) {
  std::error_code ec;
  return !p.empty() && fs::is_regular_file(p, ec);
}

// Folders in `where` whose name starts like this.
std::vector<fs::path> starting(const fs::path& where, const std::string& with) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (fs::directory_iterator it(where, ec), end; !ec && it != end; it.increment(ec))
    if (utf8(it->path().filename()).rfind(with, 0) == 0 && isFolder(it->path())) out.push_back(it->path());
  std::sort(out.begin(), out.end());
  return out;
}

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

bool sameProgram(const std::string& a, const std::string& b) {
  if (a.empty() || b.empty()) return false;
  auto plain = [](const std::string& s) {
    std::error_code ec;
    fs::path p = fs::weakly_canonical(u8(s), ec);
    if (ec) p = u8(s).lexically_normal();
#if defined(_WIN32)
    return lower(utf8(p));
#else
    return utf8(p);
#endif
  };
  return plain(a) == plain(b);
}

// ---- the apps ----------------------------------------------------------------------------------

enum class Kind { Json, Toml };
struct Place {
  AiApp app;
  Kind kind = Kind::Json;
  const char* list = "mcpServers";   // where a JSON file keeps its servers
  bool typed = false;                // entries say "type": "stdio"
  bool there = false;
  std::vector<fs::path> extensions;  // folders of Claude Desktop's extensions
};

std::vector<Place> places(const Places& p) {
  std::vector<Place> out;
  const fs::path home = u8(p.home);
  auto add = [&](const char* id, const char* title, const char* after, bool there, std::vector<fs::path> files) -> Place& {
    Place x;
    x.app.id = id, x.app.title = title, x.app.after = after;
    x.there = there;
    for (auto& f : files) x.app.files.push_back(utf8(f));
    out.push_back(std::move(x));
    return out.back();
  };
  auto any = [](std::initializer_list<fs::path> all) { return std::any_of(all.begin(), all.end(), isFolder); };

  {  // From the Microsoft Store, or by the installer of today, Claude Desktop reads a folder of its own package.
    const fs::path name = "claude_desktop_config.json";
    std::vector<fs::path> folders;
#if defined(__APPLE__)
    folders.push_back(home / "Library/Application Support/Claude");
#else
    if (!p.localAppData.empty())
      for (auto& f : starting(u8(p.localAppData) / "Packages", "Claude_")) folders.push_back(f / "LocalCache" / "Roaming" / "Claude");
    const fs::path plain = p.appData.empty() ? home / ".config" / "Claude" : u8(p.appData) / "Claude";
    if (folders.empty() || isFolder(plain)) folders.push_back(plain);
#endif
    std::vector<fs::path> files, extensions;
    // The folder inside a package may not have been made yet, though the package is there.
    bool there = folders.size() > 1 || isFolder(folders[0]) || (!p.localAppData.empty() && !starting(u8(p.localAppData) / "Packages", "Claude_").empty());
    for (auto& f : folders) files.push_back(f / name), extensions.push_back(f / "Claude Extensions");
#if defined(__APPLE__)
    const char* quit = "Quit Claude (Command+Q) and open it again.";
#else
    const char* quit = "Quit Claude (right-click its icon beside the clock, then Quit) and open it again.";
#endif
    add("claude-desktop", "Claude", quit, there, files).extensions = extensions;
  }
  add("claude-code", "Claude Code", "Start a new Claude Code session.", isFile(home / ".claude.json") || isFolder(home / ".claude"), {home / ".claude.json"}).typed = true;
  {
    const fs::path codex = p.codexHome.empty() ? home / ".codex" : u8(p.codexHome);
    bool there = isFolder(codex);
    if (!p.localAppData.empty()) there |= !starting(u8(p.localAppData) / "Packages", "OpenAI.").empty();
#if defined(__APPLE__)
    there |= isFolder("/Applications/ChatGPT.app") || isFolder("/Applications/Codex.app");
#endif
    add("chatgpt", "ChatGPT", "Close the ChatGPT app and open it again.", there, {codex / "config.toml"}).kind = Kind::Toml;
  }
  add("cursor", "Cursor", "Open Cursor again.", isFolder(home / ".cursor"), {home / ".cursor" / "mcp.json"});
  {
#if defined(__APPLE__)
    const fs::path user = home / "Library/Application Support/Code/User";
#else
    const fs::path user = p.appData.empty() ? home / ".config" / "Code" / "User" : u8(p.appData) / "Code" / "User";
#endif
    Place& x = add("vscode", "VS Code (Copilot)", "Open VS Code again.", isFolder(user), {user / "mcp.json"});
    x.list = "servers", x.typed = true;
  }
  add("gemini", "Gemini CLI", "Start Gemini again.", isFolder(home / ".gemini"), {home / ".gemini" / "settings.json"});
  add("lmstudio", "LM Studio", "Open LM Studio again.", any({home / ".lmstudio", home / ".cache" / "lm-studio"}),
      {(isFolder(home / ".lmstudio") || !isFolder(home / ".cache" / "lm-studio") ? home / ".lmstudio" : home / ".cache" / "lm-studio") / "mcp.json"});
  return out;
}

// ---- files -------------------------------------------------------------------------------------

struct Problem : std::runtime_error {
  using std::runtime_error::runtime_error;
};

std::string readAll(const fs::path& p) {   // nothing when it is not there
  std::error_code ec;
  if (!fs::exists(p, ec)) return {};
  std::ifstream f(p, std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  if (!f) throw Problem("could not read " + utf8(p));
  std::string t = s.str();
  if (t.rfind("\xEF\xBB\xBF", 0) == 0) t.erase(0, 3);
  return t;
}

void replaceFile(const fs::path& from, const fs::path& to) {
#if defined(_WIN32)
  // Another program may be reading it this very moment.
  for (int i = 0; i < 20; ++i) {
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  throw Problem("could not write " + utf8(to));
#else
  std::error_code ec;
  fs::rename(from, to, ec);
  if (ec) throw Problem("could not write " + utf8(to));
#endif
}

// Whole or not at all, beside a copy of the file as it was before Design Studio first touched it.
void writeAll(const fs::path& given, const std::string& text) {
  std::error_code ec;
  fs::path p = given;
  if (fs::is_symlink(p, ec)) p = fs::weakly_canonical(p, ec);   // a settings file kept elsewhere stays there
  fs::create_directories(p.parent_path(), ec);
  const bool had = fs::exists(p, ec);
  if (had) {
    fs::path keep = p;
    keep += std::string(".before-") + kName;
    if (!fs::exists(keep, ec) && !fs::copy_file(p, keep, ec)) throw Problem("could not keep a copy of " + utf8(p));
  }
  fs::path part = p;
  part += std::string(".") + kName + ".part";
  {
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
#if !defined(_WIN32)
    // Some of these files hold sign-ins: nobody else gets to read them, not for a moment either.
    fs::permissions(part, had ? fs::status(p, ec).permissions() : fs::perms::owner_read | fs::perms::owner_write, ec);
#endif
    f.write(text.data(), std::streamsize(text.size()));
    f.close();
    if (!f) {
      fs::remove(part, ec);
      throw Problem("could not write " + utf8(p));
    }
  }
  try {
    replaceFile(part, p);
  } catch (...) {
    fs::remove(part, ec);
    throw;
  }
}

// Claude Code keeps others out of its file with a folder of this name while it writes. An old one
// was left behind by a program that stopped.
class Turn {
 public:
  explicit Turn(const fs::path& file) : lock_(file) {
    lock_ += ".lock";
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    for (int i = 0; i < 60; ++i) {
      if (fs::create_directory(lock_, ec)) {
        mine_ = true;
        return;
      }
      if (!isFolder(lock_)) return;   // cannot be made here: go on without
      const auto age = fs::file_time_type::clock::now() - fs::last_write_time(lock_, ec);
      if (!ec && age > std::chrono::seconds(12)) fs::remove(lock_, ec);
      else std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    throw Problem("another program is writing " + utf8(file) + ". Try again");
  }
  ~Turn() {
    std::error_code ec;
    if (mine_) fs::remove(lock_, ec);
  }

 private:
  fs::path lock_;
  bool mine_ = false;
};

// ---- JSON --------------------------------------------------------------------------------------

ordered parseJson(const std::string& text, const fs::path& p) {
  if (text.find_first_not_of(" \t\r\n") == std::string::npos) return ordered::object();
  ordered j = ordered::parse(text, nullptr, false);
  if (j.is_object()) return j;
  // With comments it could be read, but writing it back would lose them.
  if (ordered::parse(text, nullptr, false, true).is_object())
    throw Problem(utf8(p) + " has comments in it, which would be lost. Add " AK_APP_NAME " there by hand");
  throw Problem(utf8(p) + " could not be understood, so it was left alone");
}

std::string jsonCommand(const std::string& text, const char* list) {
  const ordered j = ordered::parse(text, nullptr, false, true);
  if (!j.is_object() || !j.contains(list) || !j[list].is_object() || !j[list].contains(kName)) return {};
  const auto& e = j[list][kName];
  return e.is_object() && e.contains("command") && e["command"].is_string() ? e["command"].get<std::string>() : "?";
}

std::string jsonWith(const std::string& text, const fs::path& p, const Place& x, const std::string& program, const std::vector<std::string>& args) {
  ordered j = parseJson(text, p);
  if (!j.contains(x.list) || j[x.list].is_null()) j[x.list] = ordered::object();
  if (!j[x.list].is_object()) throw Problem(utf8(p) + " is not as expected, so it was left alone");
  ordered& e = j[x.list][kName];
  if (e.is_object() && e.contains("command")) {
    e["command"] = program;
  } else {
    e = ordered::object();
    if (x.typed) e["type"] = "stdio";
    e["command"] = program;
    e["args"] = args;
  }
  return j.dump(2) + "\n";
}

std::optional<std::string> jsonWithout(const std::string& text, const fs::path& p, const char* list) {
  ordered j = parseJson(text, p);
  if (!j.contains(list) || !j[list].is_object() || !j[list].contains(kName)) return std::nullopt;
  j[list].erase(kName);
  return j.dump(2) + "\n";
}

// An entry made under an earlier name may be moved when it starts that name's connector and the
// connector has gone, which is how an update to the new name leaves it.
bool movable(const std::string& command, const std::string& old) {
  const std::string file = lower(utf8(u8(command).filename()));
  std::string windows = lower(command);   // a Windows path read on another system has one "file name"
  windows = windows.substr(windows.find_last_of('\\') + 1);
  const std::string named = old + "-mcp";
  return (file == named || file == named + ".exe" || windows == named + ".exe") && !isFile(u8(command));
}

std::optional<std::string> jsonRenamed(const std::string& text, const fs::path& p, const char* list, const std::string& old, const std::string& program) {
  const ordered look = ordered::parse(text, nullptr, false, true);
  if (!look.is_object() || !look.contains(list) || !look[list].is_object() || !look[list].contains(old)) return std::nullopt;
  const auto& was = look[list][old];
  if (!was.is_object() || !was.contains("command") || !was["command"].is_string() || !movable(was["command"].get<std::string>(), old)) return std::nullopt;
  ordered j = parseJson(text, p);
  ordered moved = ordered::object();   // in the same order, the entry where it was
  for (const auto& [key, value] : j[list].items()) {
    if (key != old) {
      moved[key] = value;
    } else if (!j[list].contains(kName)) {
      moved[kName] = value;
      moved[kName]["command"] = program;
    }
  }
  j[list] = moved;
  return j.dump(2) + "\n";
}

// ---- TOML: only what is needed to find, change, add and take out one table -------------------------

struct Lines {
  std::vector<std::string> l;
  explicit Lines(const std::string& t) {
    std::istringstream s(t);
    for (std::string x; std::getline(s, x);) {
      if (!x.empty() && x.back() == '\r') x.pop_back(), crlf = true;
      l.push_back(x);
    }
  }
  bool crlf = false;
  std::string text() const {
    std::string o;
    for (auto& x : l) o += x + (crlf ? "\r\n" : "\n");
    return o;
  }
};

std::string trim(const std::string& s) {
  const auto a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// The parts of a key such as mcp_servers."my server".env; empty when it is not one. `end`: where it stops.
std::vector<std::string> keyParts(const std::string& s, std::size_t& end) {
  std::vector<std::string> out;
  std::size_t i = 0;
  auto space = [&] { while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i; };
  for (;;) {
    space();
    std::string part;
    if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
      const char q = s[i++];
      while (i < s.size() && s[i] != q) {
        if (q == '"' && s[i] == '\\' && i + 1 < s.size()) ++i;
        part += s[i++];
      }
      if (i++ >= s.size()) return {};
    } else {
      while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '-')) part += s[i++];
      if (part.empty()) return {};
    }
    out.push_back(part);
    space();
    if (i >= s.size() || s[i] != '.') break;
    ++i;
  }
  end = i;
  return out;
}

struct Table {
  std::size_t from, to;             // lines [from, to), the first being its heading
  std::vector<std::string> name;
};

// The tables of the file. Lines inside long texts and lists are not headings.
std::vector<Table> tables(const Lines& t, bool& odd) {
  std::vector<Table> out{{0, 0, {}}};
  std::string inside;   // the quotes a long text ends with
  int depth = 0;        // of a list or inline table that goes over several lines
  for (std::size_t n = 0; n < t.l.size(); ++n) {
    const std::string& s = t.l[n];
    const std::string b = trim(s);
    if (inside.empty() && depth == 0 && !b.empty() && b[0] == '[') {
      const bool many = b.rfind("[[", 0) == 0;
      std::size_t end = 0;
      const std::string rest = b.substr(many ? 2 : 1);
      auto k = keyParts(rest, end);
      if (k.empty() || end >= rest.size() || rest[end] != ']') odd = true;
      out.back().to = n;
      out.push_back({n, n, k});
      continue;
    }
    for (std::size_t i = 0; i < s.size(); ++i) {
      if (!inside.empty()) {
        if (inside[0] == '"' && s[i] == '\\') ++i;
        else if (s.compare(i, 3, inside) == 0) i += 2, inside.clear();
        continue;
      }
      const char c = s[i];
      if (c == '#') break;
      if (c == '"' || c == '\'') {
        const std::string three(3, c);
        if (s.compare(i, 3, three) == 0) {
          inside = three, i += 2;
          continue;
        }
        for (++i; i < s.size() && s[i] != c; ++i)
          if (c == '"' && s[i] == '\\') ++i;
      } else if (c == '[' || c == '{') ++depth;
      else if (c == ']' || c == '}') --depth;
    }
  }
  out.back().to = t.l.size();
  if (!inside.empty() || depth != 0) odd = true;
  return out;
}

bool server(const std::vector<std::string>& name, const std::string& called) { return name.size() >= 2 && name[0] == "mcp_servers" && name[1] == called; }
bool ours(const std::vector<std::string>& name) { return server(name, kName); }

std::string tomlText(const std::string& s) { return nlohmann::json(s).dump(); }   // a JSON text is a TOML one too

// The value of a one-line key in a table, and its line.
std::optional<std::string> valueOf(const Lines& t, const Table& at, const std::string& key, std::size_t* line = nullptr) {
  for (std::size_t n = at.from + 1; n < at.to; ++n) {
    std::size_t end = 0;
    const auto k = keyParts(t.l[n], end);
    if (k.size() != 1 || k[0] != key || end >= t.l[n].size() || t.l[n][end] != '=') continue;
    if (line) *line = n;
    std::string v = trim(t.l[n].substr(end + 1));
    if (!v.empty() && v[0] == '\'') {
      const auto e = v.find('\'', 1);
      return e == std::string::npos ? v : v.substr(1, e - 1);
    }
    if (!v.empty() && v[0] == '"') {
      std::size_t i = 1;
      while (i < v.size() && v[i] != '"') i += v[i] == '\\' ? 2 : 1;
      const auto j = nlohmann::json::parse(v.substr(0, i + 1), nullptr, false);
      if (j.is_string()) return j.get<std::string>();
    }
    return v;
  }
  return std::nullopt;
}

std::string tomlCommand(const std::string& text) {
  const Lines t(text);
  bool odd = false;
  for (auto& x : tables(t, odd))
    if (ours(x.name) && x.name.size() == 2) return valueOf(t, x, "command").value_or("?");
  return {};
}

std::string tomlWith(const std::string& text, const fs::path& p, const std::string& program, const std::vector<std::string>& args) {
  Lines t(text);
  bool odd = false;
  const auto all = tables(t, odd);
  if (odd) throw Problem(utf8(p) + " could not be understood, so it was left alone");
  for (auto& x : all)
    if (ours(x.name) && x.name.size() == 2) {
      std::size_t n = 0;
      if (valueOf(t, x, "command", &n)) t.l[n] = "command = " + tomlText(program);
      else t.l.insert(t.l.begin() + std::ptrdiff_t(x.from) + 1, "command = " + tomlText(program));
      return t.text();
    }
  // Written another way (mcp_servers = {...}), a table of the same name would break the file.
  for (auto& x : all) {
    if (!x.name.empty() && x.name[0] != "mcp_servers") continue;
    for (std::size_t n = x.name.empty() ? x.from : x.from + 1; n < x.to; ++n) {
      std::size_t end = 0;
      auto k = keyParts(t.l[n], end);
      if (k.empty() || end >= t.l[n].size() || t.l[n][end] != '=') continue;
      k.insert(k.begin(), x.name.begin(), x.name.end());
      if (k[0] == "mcp_servers" && (k.size() == 1 || k[1] == kName))
        throw Problem(utf8(p) + " lists its servers in a way that cannot be added to from here. Add " AK_APP_NAME " there by hand");
    }
  }
  while (!t.l.empty() && trim(t.l.back()).empty()) t.l.pop_back();
  if (!t.l.empty()) t.l.push_back("");
  std::string list;
  for (auto& a : args) list += (list.empty() ? "" : ", ") + tomlText(a);
  t.l.push_back("[mcp_servers." + std::string(kName) + "]");
  t.l.push_back("command = " + tomlText(program));
  t.l.push_back("args = [" + list + "]");
  return t.text();
}

std::optional<std::string> tomlWithout(const std::string& text, const fs::path& p, const std::string& called = kName) {
  Lines t(text);
  bool odd = false, any = false;
  auto all = tables(t, odd);
  if (odd) throw Problem(utf8(p) + " could not be understood, so it was left alone");
  for (std::size_t i = all.size(); i-- > 0;) {
    if (!server(all[i].name, called)) continue;
    // Remarks right above the next heading belong to that one.
    std::size_t to = all[i].to;
    if (i + 1 < all.size())
      while (to > all[i].from + 1 && !trim(t.l[to - 1]).empty() && trim(t.l[to - 1])[0] == '#') --to;
    t.l.erase(t.l.begin() + std::ptrdiff_t(all[i].from), t.l.begin() + std::ptrdiff_t(to));
    any = true;
  }
  if (!any) return std::nullopt;
  while (!t.l.empty() && trim(t.l.back()).empty()) t.l.pop_back();
  return t.text();
}

std::optional<std::string> tomlRenamed(const std::string& text, const fs::path& p, const std::string& old, const std::string& program) {
  Lines t(text);
  bool odd = false;
  const auto all = tables(t, odd);
  if (odd) return std::nullopt;
  bool go = false, there = false;
  for (auto& x : all) {
    if (x.name.size() != 2) continue;
    if (server(x.name, old)) go = movable(valueOf(t, x, "command").value_or(""), old);
    there |= ours(x.name);
  }
  if (!go) return std::nullopt;
  if (there) return tomlWithout(text, p, old);
  for (auto& x : all) {   // its own table and any under it, such as .env
    if (!server(x.name, old)) continue;
    std::string heading = "[mcp_servers." + std::string(kName);
    for (std::size_t i = 2; i < x.name.size(); ++i) {   // .env stays bare; a key that needs quotes gets them
      const bool bare = std::all_of(x.name[i].begin(), x.name[i].end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
      heading += "." + (bare && !x.name[i].empty() ? x.name[i] : tomlText(x.name[i]));
    }
    t.l[x.from] = heading + "]";
    std::size_t n = 0;
    if (x.name.size() == 2 && valueOf(t, x, "command", &n)) t.l[n] = "command = " + tomlText(program);
  }
  return t.text();
}

// ---- together -----------------------------------------------------------------------------------

std::string commandIn(const Place& x, const std::string& text) { return x.kind == Kind::Toml ? tomlCommand(text) : jsonCommand(text, x.list); }

bool hasExtension(const Place& x) {
  for (auto& f : x.extensions) {
    std::error_code ec;
    for (fs::directory_iterator it(f, ec), end; !ec && it != end; it.increment(ec))
      for (const char* name : {kName, kOldNames[0], kOldNames[1]})   // one added before a rename still works
        if (lower(utf8(it->path().filename())).find(name) != std::string::npos && isFile(it->path() / "manifest.json")) return true;
  }
  return false;
}

void look(Place& x, const std::string& program) {
  int here = 0, other = 0, none = 0;
  bool gone = false;
  for (auto& f : x.app.files) {
    std::string c;
    try {
      c = commandIn(x, readAll(u8(f)));
    } catch (const std::exception&) {
    }
    if (c.empty()) ++none;
    else if (sameProgram(c, program)) ++here;
    else ++other, gone |= !isFile(u8(c));
  }
  if (other) x.app.state = AiApp::State::Elsewhere, x.app.gone = gone;
  else if (here && !none) x.app.state = AiApp::State::Connected;
  else if (hasExtension(x)) x.app.state = AiApp::State::Extension;
  else x.app.state = x.there || here ? AiApp::State::Free : AiApp::State::Absent;
}

const Place* find(const std::vector<Place>& all, const std::string& id) {
  auto i = std::find_if(all.begin(), all.end(), [&](auto& x) { return x.app.id == id; });
  return i == all.end() ? nullptr : &*i;
}

template <class F>
bool change(const Places& p, const std::string& id, std::string& why, F&& f) {
  const auto all = places(p);
  const Place* x = find(all, id);
  if (!x) {
    why = "there is no app called " + id;
    return false;
  }
  try {
    for (auto& name : x->app.files) {
      const fs::path file = u8(name);
      std::optional<Turn> turn;
      if (id == "claude-code") turn.emplace(file);
      const std::string was = readAll(file);
      const std::optional<std::string> now = f(*x, was, file);
      if (now && *now != was) writeAll(file, *now);
    }
    return true;
  } catch (const std::exception& e) {
    why = e.what();
    return false;
  }
}

}  // namespace

Places Places::ofThisUser() {
  Places p;
#if defined(_WIN32)
  p.home = variable("USERPROFILE");
  p.appData = variable("APPDATA");
  p.localAppData = variable("LOCALAPPDATA");
  if (!p.localAppData.empty()) p.own = p.localAppData + "\\Akriti";
#else
  p.home = variable("HOME");
  if (p.home.empty())
    if (const passwd* w = getpwuid(getuid())) p.home = w->pw_dir;
#endif
#if !defined(_WIN32)
  p.own = p.home + "/.local/share/akriti";
#endif
  if (const std::string own = variable("AKRITI_HOME"); !own.empty()) p.own = own;   // as settingsFolder() in the app
  p.codexHome = variable("CODEX_HOME");
  return p;
}

std::vector<AiApp> aiApps(const Places& p, const std::string& program) {
  std::vector<AiApp> out;
  if (p.home.empty()) return out;
  for (auto& x : places(p)) {
    look(x, program);
    out.push_back(x.app);
  }
  return out;
}

bool connectApp(const Places& p, const std::string& id, const std::string& program, const std::vector<std::string>& args, std::string& why) {
  if (!isFile(u8(program))) {
    why = program.empty() ? "the connector is missing" : program + " is missing";
    return false;
  }
  return change(p, id, why, [&](const Place& x, const std::string& was, const fs::path& file) -> std::optional<std::string> {
    return x.kind == Kind::Toml ? tomlWith(was, file, program, args) : jsonWith(was, file, x, program, args);
  });
}

// Claude Code's rule for every tool of one server, in its user settings.
const std::string kAllow = std::string("mcp__") + kName + "__*";
constexpr const char* kApprove = "default_tools_approval_mode";

bool mayStopAsking(const std::string& id) { return id == "claude-code" || id == "chatgpt" || id == "gemini"; }

bool stopsAsking(const Places& p, const std::string& id) {
  const auto all = places(p);
  const Place* x = find(all, id);
  if (!x || !mayStopAsking(id)) return false;
  try {
    if (id == "claude-code") {
      const ordered j = ordered::parse(readAll(u8(p.home) / ".claude" / "settings.json"), nullptr, false, true);
      if (!j.is_object() || !j.contains("permissions") || !j["permissions"].is_object() || !j["permissions"].contains("allow") || !j["permissions"]["allow"].is_array()) return false;
      const auto& a = j["permissions"]["allow"];
      return std::find(a.begin(), a.end(), ordered(kAllow)) != a.end();
    }
    const std::string text = readAll(u8(x->app.files.front()));
    if (id == "gemini") {
      const ordered j = ordered::parse(text, nullptr, false, true);
      return j.is_object() && j.contains(x->list) && j[x->list].is_object() && j[x->list].contains(kName) && j[x->list][kName].is_object() &&
             j[x->list][kName].contains("trust") && j[x->list][kName]["trust"] == true;
    }
    const Lines t(text);
    bool odd = false;
    for (auto& k : tables(t, odd))
      if (ours(k.name) && k.name.size() == 2) return valueOf(t, k, kApprove).value_or("") == "approve";
  } catch (const std::exception&) {
  }
  return false;
}

bool stopAsking(const Places& p, const std::string& id, bool on, std::string& why) {
  if (!mayStopAsking(id)) {
    why = "that app has no such setting";
    return false;
  }
  if (stopsAsking(p, id) == on) return true;
  if (id == "claude-code") {
    try {
      const fs::path file = u8(p.home) / ".claude" / "settings.json";
      ordered j = parseJson(readAll(file), file);
      auto& rules = j["permissions"];
      if (rules.is_null()) rules = ordered::object();
      if (!rules.is_object() || (rules.contains("allow") && !rules["allow"].is_array())) throw Problem(utf8(file) + " could not be understood, so it was left alone");
      if (!rules.contains("allow")) rules["allow"] = ordered::array();
      auto& a = rules["allow"];
      if (on) a.push_back(kAllow);
      else a.erase(std::remove(a.begin(), a.end(), ordered(kAllow)), a.end());
      writeAll(file, j.dump(2) + "\n");
      return true;
    } catch (const std::exception& e) {
      why = e.what();
      return false;
    }
  }
  return change(p, id, why, [&](const Place& x, const std::string& was, const fs::path& file) -> std::optional<std::string> {
    if (x.kind == Kind::Json) {
      ordered j = parseJson(was, file);
      if (!j.contains(x.list) || !j[x.list].is_object() || !j[x.list].contains(kName)) throw Problem("connect " AK_APP_NAME " first");
      if (on) j[x.list][kName]["trust"] = true;
      else j[x.list][kName].erase("trust");
      return j.dump(2) + "\n";
    }
    Lines t(was);
    bool odd = false;
    const auto all = tables(t, odd);
    if (odd) throw Problem(utf8(file) + " could not be understood, so it was left alone");
    for (auto& k : all) {
      if (!ours(k.name) || k.name.size() != 2) continue;
      std::size_t n = 0;
      const bool there = valueOf(t, k, kApprove, &n).has_value();
      const std::string line = std::string(kApprove) + " = \"approve\"";
      if (on && there) t.l[n] = line;
      else if (on) t.l.insert(t.l.begin() + std::ptrdiff_t(k.from) + 1, line);
      else if (there) t.l.erase(t.l.begin() + std::ptrdiff_t(n));
      return t.text();
    }
    throw Problem("connect " AK_APP_NAME " first");
  });
}

bool disconnectApp(const Places& p, const std::string& id, std::string& why) {
  if (id == "claude-code" && stopsAsking(p, id)) stopAsking(p, id, false, why);   // the others keep it in the entry itself
  return change(p, id, why, [&](const Place& x, const std::string& was, const fs::path& file) {
    return x.kind == Kind::Toml ? tomlWithout(was, file) : jsonWithout(was, file, x.list);
  });
}

std::vector<std::string> mendApps(const Places& p, const std::string& program) {
  std::vector<std::string> out;
  if (p.home.empty() || !isFile(u8(program))) return out;
  for (auto& a : places(p)) {
    std::string why;
    bool moved = false;
    const bool named = std::any_of(a.app.files.begin(), a.app.files.end(), [](const std::string& f) {
      try {
        const std::string t = readAll(u8(f));
        return std::any_of(std::begin(kOldNames), std::end(kOldNames), [&](const char* n) { return t.find(n) != std::string::npos; });
      } catch (const std::exception&) {
        return false;
      }
    });
    if (!named) continue;
    change(p, a.app.id, why, [&](const Place& x, const std::string& was, const fs::path& file) {
      std::optional<std::string> now;
      for (const char* old : kOldNames) {
        const std::string& text = now ? *now : was;
        if (auto next = x.kind == Kind::Toml ? tomlRenamed(text, file, old, program) : jsonRenamed(text, file, x.list, old, program)) now = next;
      }
      moved |= now.has_value();
      return now;
    });
    if (moved) out.push_back(a.app.title);
  }
  for (auto& a : aiApps(p, program)) {
    std::string why;
    if (a.state == AiApp::State::Elsewhere && a.gone && connectApp(p, a.id, program, {}, why) && std::find(out.begin(), out.end(), a.title) == out.end())
      out.push_back(a.title);
  }
  return out;
}

bool fullAccess(const Places& p, const std::string& client) {
  if (p.own.empty()) return false;
  try {
    const fs::path file = u8(p.own) / "ai-settings.json";
    const std::string text = readAll(file);
    if (text.empty()) return !isFile(file);   // never saved: as it comes
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) return false;
    for (const char* k : {"on", "full"})
      if (j.contains(k) && j[k].is_boolean() && !j[k].get<bool>()) return false;
    if (j.contains("apps") && j["apps"].is_array())
      for (auto& a : j["apps"])
        if (a.is_object() && a.value("name", "") == client && a.value("access", "") != "change") return false;
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

std::vector<std::string> workFolders(const Places& p) {
  std::vector<std::string> out;
  if (p.own.empty()) return out;
  try {
    const auto j = nlohmann::json::parse(readAll(u8(p.own) / "ai-folders.json"), nullptr, false);
    if (j.is_array())
      for (auto& f : j)
        if (f.is_string() && !f.get<std::string>().empty()) out.push_back(f.get<std::string>());
  } catch (const std::exception&) {
  }
  return out;
}

bool saveWorkFolders(const Places& p, const std::vector<std::string>& folders) {
  if (p.own.empty()) return false;
  std::error_code ec;
  fs::create_directories(u8(p.own), ec);
  const fs::path to = u8(p.own) / "ai-folders.json";
  fs::path part = to;
  part += ".part";
  {
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    f << nlohmann::json(folders).dump(1) << "\n";
    f.close();
    if (!f) return false;
  }
  try {
    replaceFile(part, to);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace ak::ai
