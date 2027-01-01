#include "toolbox_impl.hpp"

#include <akriti/units.hpp>
#include <akriti/bim.hpp>
#include <akriti/geometry.hpp>
#include <akriti/io.hpp>
#include <akriti/layouts.hpp>
#include <akriti/steel/model.hpp>
#include <akriti/steel/steel.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <set>
#include <sstream>

namespace ak::ai {

namespace fs = std::filesystem;

namespace detail {
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

double round6(double v) {
  if (!std::isfinite(v)) return 0;
  // Six decimals, and no more digits than the kernel's own precision is worth.
  char b[40];
  std::snprintf(b, sizeof b, "%.11g", std::round(v * 1e6) / 1e6);
  return std::strtod(b, nullptr) + 0.0;
}
BBox modelBox(const Document& d) {
  BBox b;
  for (auto& [id, o] : d.state().objects)
    if (o->space == 0) b.add(measure::box(*o));
  return b;
}
json tidy(double v) {   // 150, not 150.0: shorter to read
  v = round6(v);
  if (std::abs(v) < 1e15 && v == std::floor(v)) return static_cast<long long>(v);
  return v;
}
json vec(const Vec3& p) { return json::array({tidy(p.x), tidy(p.y), tidy(p.z)}); }
json boxJson(const BBox& b) {
  if (!b.valid()) return nullptr;
  return json::array({vec(b.min), vec(b.max)});
}

std::string str(const json& a, const char* k, const std::string& def) {
  if (!a.contains(k) || a[k].is_null()) return def;
  if (!a[k].is_string()) throw ToolError(std::string("\"") + k + "\" must be text");
  return a[k].get<std::string>();
}
bool flag(const json& a, const char* k, bool def) {
  if (!a.contains(k) || a[k].is_null()) return def;
  if (!a[k].is_boolean()) throw ToolError(std::string("\"") + k + "\" must be true or false");
  return a[k].get<bool>();
}
double number(const json& a, const char* k, double def, double lo, double hi) {
  if (!a.contains(k) || a[k].is_null()) return def;
  if (!a[k].is_number()) throw ToolError(std::string("\"") + k + "\" must be a number");
  return std::clamp(a[k].get<double>(), lo, hi);
}

// ---- files
static fs::path toPath(const std::string& u) { return fs::path(std::u8string(u.begin(), u.end())); }

static std::string fullPath(std::string p) {
  if (p.size() > 1 && p.front() == '"' && p.back() == '"') p = p.substr(1, p.size() - 2);
  if (p.empty()) throw ToolError("Give the full path of the file");
  for (unsigned char c : p)
    if (c < 32) throw ToolError("A path cannot hold control characters");
  // Asking Windows for \\server\share would send this computer's sign-in to that server.
  if (p.rfind("\\\\", 0) == 0 || p.rfind("//", 0) == 0 || p.find("://") != std::string::npos)
    throw ToolError("Only files on this computer or on a mapped drive can be used, not network addresses");
  fs::path f = toPath(p);
  if (!f.is_absolute()) throw ToolError("Give the full path of the file, not \"" + plainText(p, 120) + "\"");
#if defined(_WIN32)
  // "notes.txt:hidden" is a hidden stream, and CON or NUL are devices.
  if (p.find(':', 2) != std::string::npos) throw ToolError("That is not a usable file name");
#endif
  auto n = f.lexically_normal().u8string();
  return std::string(n.begin(), n.end());
}

std::string extensionOf(const std::string& path) {
  auto e = toPath(path).extension().u8string();
  std::string s = lower(std::string(e.begin(), e.end()));
  return s.empty() ? s : s.substr(1);
}

static const char* const kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string base64Text(const std::vector<std::uint8_t>& in) {
  std::string b;
  b.reserve(in.size() * 4 / 3 + 4);
  for (std::size_t i = 0; i < in.size(); i += 3) {
    const std::uint32_t v = std::uint32_t(in[i]) << 16 | (i + 1 < in.size() ? in[i + 1] << 8 : 0) | (i + 2 < in.size() ? in[i + 2] : 0);
    b += kBase64[v >> 18];
    b += kBase64[(v >> 12) & 63];
    b += i + 1 < in.size() ? kBase64[(v >> 6) & 63] : '=';
    b += i + 2 < in.size() ? kBase64[v & 63] : '=';
  }
  return b;
}
std::vector<std::uint8_t> fromBase64(const std::string& text) {
  std::vector<std::uint8_t> out;
  std::uint32_t v = 0;
  int bits = 0;
  for (char c : text) {
    const char* at = c ? std::strchr(kBase64, c) : nullptr;
    if (!at) continue;
    v = v << 6 | std::uint32_t(at - kBase64);
    if ((bits += 6) >= 8) bits -= 8, out.push_back(std::uint8_t(v >> bits & 255));
  }
  return out;
}

bool has(const std::vector<std::string>& v, const std::string& ext) {
  return std::any_of(v.begin(), v.end(), [&](auto& x) { return lower(x) == ext || lower(x) == "." + ext; });
}

FileUse fileUse(bool write, const std::string& path) {
  FileUse u;
  u.write = write;
  u.path = fullPath(path);
  std::error_code ec;
  u.exists = fs::exists(toPath(u.path), ec);
  if (fs::is_directory(toPath(u.path), ec)) throw ToolError("That is a folder, not a file");
  if (!write && !u.exists) throw ToolError("There is no file " + plainText(u.path, 260));
  if (write && !fs::is_directory(toPath(u.path).parent_path(), ec)) throw ToolError("The folder for " + plainText(u.path, 260) + " does not exist");
  return u;
}

// ---- commands
bool namesFile(const std::string& prompt) {
  // By whole words: "Profile" is not a file.
  std::string word;
  for (const char ch : lower(prompt) + " ") {
    if (std::isalpha(static_cast<unsigned char>(ch))) {
      word += ch;
      continue;
    }
    for (const char* w : {"file", "files", "filename", "filepath", "path", "folder", "folders"})
      if (word == w) return true;
    word.clear();
  }
  return false;
}

bool writesFiles(const CommandDef& d) {
  const std::string n = lower(d.name);
  for (const char* w : {"export", "save", "print", "plot", "tofile", "capture", "report"})
    if (n.find(w) != std::string::npos) return true;
  return false;
}

Kind kindOf(const CommandDef& d, std::string& why) {
  const std::string n = lower(d.name);
  auto starts = [&](std::initializer_list<const char*> l) {
    return std::any_of(l.begin(), l.end(), [&](const char* s) { return n.rfind(s, 0) == 0; });
  };
  if (starts({"undo", "redo", "multiundo", "clearundo"}) && n.find("view") == std::string::npos) {
    why = "Use undo() alone in a script instead of " + d.name;
    return Kind::Refused;
  }
  if (n == "remembercopyoptions" || n == "repeat" || n == "exit" || n == "quit" || n == "new" || n.find("script") != std::string::npos ||
      n.find("python") != std::string::npos || n.find("plugin") != std::string::npos || starts({"mcp", "ai"})) {
    why = d.name + " is for the person only";
    return Kind::Refused;
  }
  if (starts({"open", "save", "import", "incrementalsave", "revert"}) && d.inputs.empty()) {
    why = "Use open(path), save(path) or exportTo(path) instead of " + d.name;
    return Kind::Refused;
  }
  if (starts({"export", "import", "save", "open", "print", "plot", "-print"}) || n.find("tofile") != std::string::npos ||
      n.find("fromfile") != std::string::npos)
    return Kind::File;
  for (auto& in : d.inputs)
    if (in.kind == InputKind::Text && namesFile(in.prompt)) return Kind::File;
  return d.group == "View" ? Kind::View : Kind::Model;
}

const CommandDef* findCommand(const std::string& name) {
  auto& r = CommandRegistry::instance();
  if (auto* d = r.find(name)) return d;
  return r.find("-" + name);
}

// How many letters are wrong, missing or too many.
static std::size_t slips(const std::string& a, const std::string& b) {
  std::vector<std::size_t> row(b.size() + 1);
  for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
  for (std::size_t i = 1; i <= a.size(); ++i) {
    std::size_t corner = row[0];
    row[0] = i;
    for (std::size_t j = 1; j <= b.size(); ++j) {
      const std::size_t up = row[j];
      row[j] = std::min({row[j] + 1, row[j - 1] + 1, corner + (a[i - 1] == b[j - 1] ? 0 : 1)});
      corner = up;
    }
  }
  return row[b.size()];
}
std::string closeNames(const std::string& w, const std::vector<std::string>& all) {
  std::string out;
  const std::string a = lower(w);
  if (a.size() < 3 || a.size() > 40) return out;
  for (std::size_t most = 1; most <= 2; ++most)
    for (auto& n : all)
      if (out.size() < 100 && slips(a, lower(n)) == most) out += (out.empty() ? "" : ", ") + n;
  return out;
}
std::string nearNames(const std::string& w) {
  std::vector<std::string> all;
  for (auto* c : CommandRegistry::instance().all()) all.push_back(c->name);
  std::string near = closeNames(w, all);
  if (near.empty())
  for (auto& s : CommandRegistry::instance().complete(w.substr(0, 4))) {
    near += (near.empty() ? "" : ", ") + s;
    if (near.size() > 120) break;
  }
  return near;
}

bool isDrawingFile(const std::string& path) {
  const std::string e = extensionOf(path);
  return e == "dwg" || e == "dxf" || e == "akd";
}

// The file among a command's words.
FileUse fileOfCommand(const CommandDef& d, const std::vector<std::string>& texts) {
  std::string path;
  for (auto& t : texts)
    if (path.empty() && t.find_first_of("/\\") != std::string::npos) path = t;
  if (path.empty()) throw ToolError(d.name + " uses a file: give its full path");
  const std::string n = lower(d.name);
  const bool write = writesFiles(d);
  FileUse u;
  // Some commands are given a folder and write their files into it: one question for them all.
  bool intoFolder = false;
  for (const char* c : {"exportnc", "exportplatedxf", "steelexportdrawings", "exportbitmaps", "exportlinkedblocks"}) intoFolder |= n == c;
  std::error_code ec;
  if (const fs::path at = toPath(fullPath(path)); intoFolder && fs::is_directory(at, ec)) {
    u.write = true, u.path = fullPath(path), u.folder = true;
    u.exists = !fs::is_empty(at, ec);
  } else {
    u = fileUse(write, path);
    u.folder = intoFolder;
  }
  u.line = d.name;
  return u;
}

std::string usage(const CommandDef& d, Document* doc) {
  const bool plain = std::all_of(d.name.begin(), d.name.end(), [](unsigned char c) { return std::isalnum(c); }) && !std::isdigit((unsigned char)d.name[0]);
  std::string s = plain ? "cad." + d.name + "(" : "cad[\"" + d.name + "\"](";
  bool first = true;
  for (auto& in : d.inputs) {
    std::string t;
    switch (in.kind) {
      case InputKind::Point: t = in.repeat ? "[points]" : "point"; break;
      case InputKind::Number: t = "number"; break;
      case InputKind::Integer: t = "int"; break;
      case InputKind::Text: t = "text"; break;
      case InputKind::Objects: t = in.repeat || in.minCount != 1 ? "[objects]" : "object"; break;
      case InputKind::Choice:
        for (auto& c : in.choices) t += (t.empty() ? "\"" : "|\"") + c + "\"";
        break;
    }
    s += (first ? "" : ", ") + t + " " + in.prompt + (in.defaultValue.empty() ? "" : " = " + in.defaultValue);
    first = false;
  }
  s += ")";
  if (doc && d.next && kindOf(d, s) == Kind::Model) {
    // Options show at the prompts themselves: look at the first one.
    CommandSession x(*doc);
    x.setScripted(true);
    std::string name = d.name, o;
    x.start(name);
    if (x.status() == CommandSession::Status::Collecting)
      for (auto& q : x.options()) {
        o += (o.empty() ? "" : ", ") + q.name + ": ";
        if (q.kind == OptionSpec::Action) o += "true";
        else o += q.value;
        if (q.kind == OptionSpec::List)
          for (auto& v : q.values)
            if (v != q.value) o += "|" + v;
      }
    if (x.status() == CommandSession::Status::Collecting) x.cancel();
    if (!o.empty()) s += " options {" + o + "}";
  }
  return s;
}

std::string findCommands(const std::string& query, Document& doc) {
  std::vector<std::string> words;
  std::stringstream ss(lower(query));
  bool flat = false;   // "draft hatch", "2d hatch": only that side
  for (std::string w; ss >> w;) (w == "draft" || w == "2d") && query.size() > w.size() ? void(flat = true) : words.push_back(w);
  std::string joined, why, out;
  for (auto& w : words) joined += w;
  struct Hit { int score; std::string text; };
  std::vector<Hit> hits;
  auto score = [&](const std::string& name, const std::vector<std::string>& aliases, const std::string& help, const std::string& group) {
    int s = 0;
    const std::string n = lower(name), h = lower(help), g = lower(group);
    if (n == joined || n == "-" + joined) s += 100;
    for (auto& w : words) {
      const std::string stem = w.size() > 4 && w.back() == 's' ? w.substr(0, w.size() - 1) : w;
      if (n == w) s += 20;   // "fillet edge" means FilletEdge, not Fillet
      else if (std::any_of(aliases.begin(), aliases.end(), [&](auto& x) { return lower(x) == w; })) s += words.size() == 1 ? 60 : 10;
      else if (n.find(stem) != std::string::npos) s += 12;
      if (h.find(stem) != std::string::npos) s += 5;
      if (g.find(stem) != std::string::npos) s += 2;
    }
    return s;
  };
  std::vector<std::pair<int, const CommandDef*>> three;
  for (auto* d : CommandRegistry::instance().all())
    if (!flat && kindOf(*d, why) != Kind::Refused)
      if (int s = score(d->name, d->aliases, d->help, d->group)) three.push_back({s, d});
  std::stable_sort(three.begin(), three.end(), [](auto& a, auto& b) { return a.first > b.first; });
  std::vector<std::pair<int, const draft::Command*>> two;
  for (auto& c : draft::Commands::instance().all())
    if (draftRefused(c).empty())
      if (int s = score(c.name, c.aliases, c.help, c.group)) two.push_back({s, &c});
  std::stable_sort(two.begin(), two.end(), [](auto& a, auto& b) { return a.first > b.first; });
  // One that is meant by name comes alone.
  const bool exact3 = !three.empty() && three[0].first >= 60, exact2 = !two.empty() && two[0].first >= 60;
  std::size_t n3 = exact3 ? 1 : exact2 ? 0 : 8, n2 = exact2 ? 1 : exact3 ? 0 : 6;
  for (std::size_t i = 0; i < three.size() && i < n3; ++i) out += usage(*three[i].second, i < 3 ? &doc : nullptr) + "  // " + three[i].second->help + "\n";
  for (std::size_t i = 0; i < two.size() && i < n2; ++i) out += draftUsage(two[i].second->name) + "  // 2D: " + two[i].second->help + "\n";
  auto more = [&](std::size_t have, std::size_t shown, auto name) {
    std::string l;
    for (std::size_t i = shown; i < have && i < shown + 8; ++i) l += (l.empty() ? "" : ", ") + name(i);
    return l;
  };
  std::string l = more(three.size(), n3, [&](std::size_t i) { return three[i].second->name; });
  if (!l.empty()) out += "also 3D: " + l + "\n";
  l = more(two.size(), n2, [&](std::size_t i) { return two[i].second->name; });
  if (!l.empty()) out += "also 2D: " + l + "\n";
  if (out.empty()) return "No command matches. Try other words";
  out.pop_back();
  return out;
}

ObjectId refOf(const Document& d, const std::string& r) {
  std::size_t i = r.rfind('#', 0) == 0 ? 1 : 0, n = 0;
  std::uint64_t id = 0;
  try {
    id = std::stoull(r.substr(i), &n);
  } catch (const std::exception&) {
    throw ToolError("\"" + plainText(r, 40) + "\" is not a 3D object; they are written #5");
  }
  if (!d.get(id)) throw ToolError("There is no object #" + std::to_string(id));
  const std::string part = r.substr(i + n);
  if (part.size() > 2 && part[0] == '.') {
    const int k = std::atoi(part.c_str() + 2);
    if (k > 0 && part[1] == 'f') return faceRef(id, k);
    if (k > 0 && part[1] == 'e') return edgeRef(id, k);
    if (k > 0 && part[1] == 'v') return vertexRef(id, k);
  }
  return id;
}
std::string refText(ObjectId id) {
  std::string s = "#" + std::to_string(refObject(id));
  if (isFaceRef(id)) s += ".f" + std::to_string(refFace(id));
  else if (isVertexRef(id)) s += ".v" + std::to_string(refVertex(id));
  else if (isEdgeRef(id)) s += ".e" + std::to_string(refEdge(id));
  return s;
}
std::string ranges(const std::vector<std::uint64_t>& in, char mark) {
  std::vector<std::uint64_t> v = in;
  std::sort(v.begin(), v.end());
  std::string s;
  for (std::size_t i = 0; i < v.size();) {
    std::size_t j = i;
    while (j + 1 < v.size() && v[j + 1] == v[j] + 1) ++j;
    if (s.size() > 400) return s + " and " + std::to_string(v.size() - i) + " more";
    s += (s.empty() ? "" : " ") + std::string(1, mark) + std::to_string(v[i]) + (j > i ? "-" + std::to_string(v[j]) : "");
    i = j + 1;
  }
  return s;
}

}  // namespace detail

using namespace detail;

std::string plainText(const std::string& s, std::size_t max) {
  std::string out;
  bool cut = false;
  for (std::size_t i = 0; i < s.size();) {
    unsigned char c = (unsigned char)s[i];
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    std::uint32_t u = n == 1 ? c : n == 2 ? c & 31 : n == 3 ? c & 15 : c & 7;
    bool ok = n > 0 && i + std::size_t(n) <= s.size();
    for (int k = 1; ok && k < n; ++k) {
      unsigned char x = (unsigned char)s[i + std::size_t(k)];
      if ((x >> 6) != 2) ok = false;
      u = (u << 6) | (x & 63);
    }
    if (ok && ((n == 2 && u < 0x80) || (n == 3 && u < 0x800) || (n == 4 && u < 0x10000) || u > 0x10FFFF || (u >= 0xD800 && u < 0xE000))) ok = false;
    if (!ok) {
      out += '?';
      ++i;
      continue;
    }
    // Hidden characters can carry text a person never sees.
    bool hidden = (u >= 0x200B && u <= 0x200F) || (u >= 0x202A && u <= 0x202E) || (u >= 0x2060 && u <= 0x206F) || u == 0xFEFF || u == 0xAD ||
                  (u >= 0xE0000 && u <= 0xE0FFF) || (u >= 0x7F && u < 0xA0);
    // Joiners are real letters' glue in Hindi, Tamil and other scripts.
    if (u == 0x200C || u == 0x200D) hidden = false;
    if (out.size() + std::size_t(n) > max) {
      cut = true;
      break;
    }
    if (u < 32) out += ' ';
    else if (!hidden) out.append(s, i, std::size_t(n));
    i += std::size_t(n);
  }
  return cut ? out + "..." : out;
}

std::string FileUse::key() const {
  std::string k = std::string(write ? "write|" : "read|") + (exists ? "old|" : "new|") + (replacesModel ? "replace|" : "") + path + "|" + line;
  for (auto& p : also) k += "|" + p;
  return k;
}

json ToolResult::toMcp() const {
  json content = json::array();
  if (!png.empty()) content.push_back({{"type", "image"}, {"data", base64Text(png)}, {"mimeType", "image/png"}});
  if (!data.empty())
    content.push_back({{"type", "text"}, {"text", data.dump(-1, ' ', false, json::error_handler_t::replace)}});
  return {{"content", content}, {"isError", false}};
}


// ---- hosts without a window --------------------------------------------------------------

void Host::open(const std::string& path) {
  io::loadAkr(doc(), path);
  auto g = doc().state().notes.find("akriti.graph");
  graph().fromJson(g != doc().state().notes.end() ? g->second : "");
}
void Host::import(const std::string& path) { io::importFile(doc(), path); }
void Host::save(const std::string& path) {
  if (!graph().nodes().empty()) doc().setNote("akriti.graph", graph().toJson());
  io::saveAkr(doc(), path);
}
void Host::exportTo(const std::string& path, bool selectedOnly) {
  io::ExportOptions o;
  o.selectedOnly = selectedOnly;
  if (extensionOf(path) == "ifc" && !selectedOnly && bimOnly(doc())) bimExportIfc(doc(), path);
  else if (extensionOf(path) == "ifc") CommandSession::runLine(doc(), "ExportIFC \"" + path + "\"");
  else io::exportFile(doc(), path, o);
}

// ---- calls -------------------------------------------------------------------------------------

ToolResult ToolBox::call(const std::string& tool, const json& a, const Caller& c, const std::vector<std::string>& approved, bool mayChange) {
  auto* t = findTool(tool);
  if (!t) throw ToolError("There is no tool called " + plainText(tool, 60));
  for (auto& [k, v] : a.items())
    if (!t->schema["properties"].contains(k)) {
      std::string known;
      for (auto& [n, x] : t->schema["properties"].items()) known += (known.empty() ? "" : ", ") + n;
      throw ToolError("Unknown argument \"" + plainText(k, 40) + "\" for " + t->name + (known.empty() ? "; it takes none" : "; it takes " + known));
    }
  for (auto& r : t->schema.value("required", json::array()))
    if (!a.contains(r.get<std::string>())) throw ToolError("\"" + r.get<std::string>() + "\" is missing");
  ToolResult r;
  if (tool != "run_script") host_.prepare();
  if (tool == "get_model") r.data = getModel();
  else if (tool == "run_script") {
    r.data = runScript(a, c, approved, mayChange);
    if (a.contains("see")) {
      // The work is done by now: a picture that cannot be made must not look like a failed script.
      try {
        r.png = picture({{"view", a["see"]}});
      } catch (const std::exception& e) {
        r.data["see"] = std::string("No picture: ") + e.what();
      }
    }
  } else if (tool == "see_view") r.png = picture(a);
  return r;
}

namespace {

// What "marks" writes on a 3D picture: the mark of each steel part, else its id.
std::vector<std::pair<Vec3, std::string>> pieceLabels(const Document& d, const std::vector<ObjectId>& ids) {
  std::vector<std::pair<Vec3, std::string>> out;
  const std::string sep = steel::project(d).numbering.separator;
  auto one = [&](ObjectId id) {
    if (out.size() >= 150) return;
    const auto o = d.get(id);
    if (!o || !d.isVisible(*o)) return;
    const steel::Entity* e = steel::entityOf(d, id);
    if (e) {
      const auto* p = e->as<steel::PartData>();
      if (!p || p->points.empty()) return;
      Vec3 at{0, 0, 0};
      for (const Vec3& q : p->points) at = at + q;
      const bool marked = p->partMark.number > 0;
      out.push_back({at * (1.0 / (double(p->points.size()) * units::mm(d))),  // steel is mm, the picture is in the file's unit
                     marked ? plainText(p->partMark.prefix + sep + std::to_string(p->partMark.number), 40) : "#" + std::to_string(id)});
    } else if (!ids.empty() && !o->shape.IsNull()) {
      const BBox b = geom::boundingBox(o->shape);
      if (b.valid()) out.push_back({(b.min + b.max) * 0.5, "#" + std::to_string(id)});
    }
  };
  if (!ids.empty())
    for (ObjectId id : ids) one(id);
  else {
    // Members only: plates crowd the picture, and are labelled when asked for by id.
    for (ObjectId id : steel::partIds(d))
      if (const steel::Entity* e = steel::entityOf(d, id); e && e->as<steel::PartData>() && e->as<steel::PartData>()->form == steel::PartData::Beam) one(id);
    if (out.empty())
      for (const auto& [id, o] : d.state().objects) {
        if (out.size() >= 150 || !d.isVisible(*o) || o->shape.IsNull()) continue;
        const BBox b = geom::boundingBox(o->shape);
        if (b.valid()) out.push_back({(b.min + b.max) * 0.5, "#" + std::to_string(id)});
      }
  }
  return out;
}

}  // namespace

std::vector<std::uint8_t> ToolBox::picture(const json& a) {
  PictureRequest q;
  q.view = str(a, "view", q.view);
  q.style = lower(str(a, "style", q.style));
  static const std::vector<std::string> views{"active", "perspective", "top", "bottom", "front", "back", "left", "right", "draft", "sketch"};
  const bool ofBim = lower(q.view) == "bim" || lower(q.view).rfind("bim:", 0) == 0;
  if (std::find(views.begin(), views.end(), lower(q.view)) != views.end()) q.view = lower(q.view);
  else if (const std::string kind = lower(q.view.substr(0, q.view.find(':')));
           q.view.find(':') != std::string::npos && (kind == "drawing" || kind == "joint" || kind == "assembly" || kind == "elevation" || kind == "plan"))
    return steelPicture(host_.doc(), q.view, int(number(a, "width", 1400, 600, 2400)));
  else if (!ofBim && lower(q.view).rfind("page:", 0) != 0) throw ToolError("\"view\" must be active, perspective, top, bottom, front, back, left, right, draft, sketch, page:NAME, bim:NAME (a floor or a view of the BIM model), or for steel drawing:MARK, joint:#ID, assembly:MARK, elevation:GRID or plan:LEVEL");
  if (q.style != "shaded" && q.style != "rendered" && q.style != "wireframe" && q.style != "xray") throw ToolError("\"style\" must be shaded, rendered, wireframe or xray");
  if (a.contains("ids")) {
    if (!a["ids"].is_array() || a["ids"].size() > 500) throw ToolError("\"ids\" must be a list of at most 500 objects");
    for (auto& x : a["ids"]) {
      const std::string s = x.is_string() ? x.get<std::string>() : x.is_object() && x.contains("$o") ? x["$o"].get<std::string>() : x.dump();
      if (s.size() > 1 && s[0] == 'd') q.drawn.push_back(draft::Id(std::strtoull(s.c_str() + 1, nullptr, 10)));
      else q.ids.push_back(refObject(refOf(host_.doc(), s)));
    }
  }
  q.turn = number(a, "turn", 0, -3600, 3600);
  q.width = int(number(a, "width", q.width, 200, 1600));
  q.height = int(number(a, "height", q.height, 200, 1600));
  q.marks = a.contains("marks") && a["marks"].is_boolean() && a["marks"].get<bool>();
  if (q.marks) q.labels = pieceLabels(host_.doc(), q.ids);
  if (a.contains("window")) {
    const json& w = a["window"];
    auto corner = [](const json& p) { return p.is_array() && p.size() == 2 && p[0].is_number() && p[1].is_number(); };
    if (!w.is_array() || w.size() != 2 || !corner(w[0]) || !corner(w[1])) throw ToolError("\"window\" is two corners of the 2D drawing, [[x,y],[x,y]]");
    q.window = {w[0][0].get<double>(), w[0][1].get<double>(), w[1][0].get<double>(), w[1][1].get<double>()};
    if (!a.contains("view")) q.view = "draft";
    if (q.view != "draft" && q.view != "sketch" && !ofBim) throw ToolError("\"window\" goes with the view \"draft\", \"sketch\" or \"bim:NAME\"");
  }
  if (q.view == "sketch") {
    json args{{"width", q.width}, {"height", q.height}};
    if (a.contains("window")) args["window"] = a["window"];
    const std::string url = host_.sketch("picture", args).value("png", "");
    auto png = fromBase64(url.substr(url.find(',') == std::string::npos ? 0 : url.find(',') + 1));
    if (png.empty()) throw ToolError("The picture of the sketch could not be made");
    return png;
  }
  if (ofBim) return bimPicture(bim().sync->engine(), q.view.size() > 4 ? q.view.substr(4) : std::string(), q);
  if (!q.drawn.empty() && !a.contains("view")) q.view = "draft";
  if (q.view == "draft" || lower(q.view).rfind("page:", 0) == 0) return flatPicture(host_, q);
  // A page may be open; the views show the model all the same.
  struct Model {
    Document& d;
    ViewContext was;
    explicit Model(Document& x) : d(x), was(x.view()) { d.setView({}); }
    ~Model() { d.setView(was); }
  };
  if (q.view == "active" || host_.doc().view().space() == 0) return host_.picture(q);
  const auto picked = host_.doc().selection();
  std::vector<std::uint8_t> png;
  {
    Model m(host_.doc());
    png = host_.picture(q);
  }
  host_.doc().selectOnly({picked.begin(), picked.end()});
  return png;
}

std::string ToolBox::describe(const std::string& tool, const json& a) {
  if (tool == "run_script") {
    std::string l = a.contains("label") && a["label"].is_string() ? plainText(a["label"].get<std::string>(), 80) : "";
    if (l.empty() && a.contains("code") && a["code"].is_string()) l = plainText(a["code"].get<std::string>(), 60);
    return "ran a script: " + l;
  }
  return tool == "see_view" ? "looked at a view" : "read the model";
}

std::string ToolBox::label(const json& a, const Caller& c, const std::string& fallback) const {
  std::string l = plainText(str(a, "label"), 60);
  return kUndoMark + (l.empty() ? fallback : l) + (c.panel ? "" : " (" + plainText(c.name, 30) + ")");
}

Host::BimScreen ToolBox::bim() {
  if (const auto screen = host_.bimScreen(); screen.sync) return screen;
  try {
    const auto from = std::chrono::steady_clock::now();
    if (!engine_) engine_ = BimEngine::start(), engineLoaded_ = false;
    const auto& model = host_.doc().bimModel();
    if (!engineLoaded_ || engineFile_ != host_.fileKey() || engineHas_ != model) {
      engine_->sync().load(model.get());
      engineLoaded_ = true, engineFile_ = host_.fileKey(), engineHas_ = model;
    }
    waited_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
  } catch (const std::exception& e) {
    engine_.reset();
    throw ToolError(std::string("BIM: ") + e.what());
  }
  return {&engine_->sync(), engine_->port()};
}

// Short on purpose: it is read at the start of nearly every conversation.
json ToolBox::getModel() const {
  const Document& d = host_.doc();
  auto& st = d.state();
  json j;
  if (!host_.filePath().empty()) j["file"] = plainText(host_.filePath(), 400);
  if (host_.unsaved()) j["unsaved"] = true;
  j["units"] = std::string("mm") + (st.units == LengthUnit::Millimetre ? "" : std::string(" (the file is saved in ") + unitName(st.units) + ")");
  std::map<std::string, int> kinds, classes;
  std::map<LayerId, int> perLayer;
  for (auto& [id, o] : st.objects) {
    ++kinds[lower(geomKindName(o->kind()))], ++perLayer[o->layer];
    if (o->bim && !o->bim->ifcClass.empty()) ++classes[plainText(o->bim->ifcClass, 40)];
  }
  j["objects"] = kinds;
  if (!st.objects.empty()) j["box"] = boxJson(modelBox(d));
  json layers = json::object();
  for (auto& l : st.layers) {
    int n = perLayer.count(l.id) ? perLayer[l.id] : 0;
    if (layers.size() >= 80 && !n) continue;
    if (layers.size() >= 200) break;
    std::string s = std::to_string(n);
    if (!l.visible) s += " off";
    if (l.locked) s += " locked";
    if (l.id == st.currentLayer) s += " current";
    layers[plainText(d.layerPath(l.id))] = s == std::to_string(n) ? json(n) : json(s);
  }
  j["layers"] = layers;
  std::vector<std::uint64_t> sel(d.selection().begin(), d.selection().end());
  if (!sel.empty()) j["selected"] = ranges(sel, '#');
  if (const std::string words = steelWords(d, {sel.begin(), sel.end()}); !words.empty()) j["picked"] = words;
  if (!classes.empty()) j["building"] = classes;
  if (json st_ = detail::steelSummary(d); !st_.is_null()) j["steel"] = st_;
  if (d.bimModel()) {
    try {
      j["bim"] = bimSummary(const_cast<ToolBox*>(this)->bim().sync->engine());
    } catch (const std::exception& e) {
      j["bim"] = std::string("A BIM model is in this file, not read: ") + e.what();
    }
  }
  if (auto lv = bim::levels(d); lv.size() > 1 || !classes.empty()) {
    json x = json::object();
    for (auto& l : lv) x[plainText(l.name, 60)] = tidy(l.elevation);
    j["levels"] = x;
  }
  if (!st.layouts.empty()) {
    json p = json::array();
    for (auto& l : st.layouts) p.push_back(plainText(l.name, 60));
    j["pages"] = p;
    if (auto* on = d.layout(d.view().space())) j["on_page"] = plainText(on->name, 60);   // commands work there now
  }
  if (auto n = host_.graph().nodes().size()) j["graph_nodes"] = n;
  if (json dr = draftSummary(host_); !dr.is_null()) j["draft"] = dr;
  if (d.undoLabel().rfind(kUndoMark, 0) == 0) j["last_ai_change"] = plainText(d.undoLabel().substr(4));
  const json screen = host_.screen();
  for (auto& [k, v] : screen.items()) j[k] = v;
  if (screen.value("screen", "") == "Sketch") {
    try {
      j["sketch"] = host_.sketch("info", json::object());
    } catch (const std::exception& e) {
      j["sketch"] = std::string("not read: ") + e.what();
    }
  }
  return j;
}

}  // namespace ak::ai
