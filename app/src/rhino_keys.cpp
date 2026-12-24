#include "rhino_keys.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <sstream>

namespace ak::app {

namespace {

std::string low(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string trimmed(const std::string& s) {
  const auto a = s.find_first_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

void append(std::string& to, unsigned c) {
  if (c < 0x80) to += char(c);
  else if (c < 0x800) (to += char(0xC0 | (c >> 6))) += char(0x80 | (c & 0x3F));
  else if (c < 0x10000) ((to += char(0xE0 | (c >> 12))) += char(0x80 | ((c >> 6) & 0x3F))) += char(0x80 | (c & 0x3F));
  else if (c < 0x110000) (((to += char(0xF0 | (c >> 18))) += char(0x80 | ((c >> 12) & 0x3F))) += char(0x80 | ((c >> 6) & 0x3F))) += char(0x80 | (c & 0x3F));
}

std::string utf8(const std::string& s) {
  const auto at = [&](std::size_t i) { return unsigned((unsigned char)s[i]); };
  if (s.size() >= 3 && at(0) == 0xEF && at(1) == 0xBB && at(2) == 0xBF) return s.substr(3);
  if (s.size() < 2) return s;
  bool little = at(0) == 0xFF && at(1) == 0xFE, big = at(0) == 0xFE && at(1) == 0xFF;
  const std::size_t from = little || big ? 2 : 0;
  if (!little && !big) little = at(0) != 0 && at(1) == 0, big = at(0) == 0 && at(1) != 0;
  if (!little && !big) return s;
  std::string out;
  for (std::size_t i = from; i + 1 < s.size(); i += 2) {
    auto unit = [&](std::size_t k) { return little ? at(k) | at(k + 1) << 8 : at(k) << 8 | at(k + 1); };
    unsigned c = unit(i);
    if (c >= 0xD800 && c < 0xDC00 && i + 3 < s.size()) c = 0x10000 + ((c - 0xD800) << 10) + (unit(i + 2) - 0xDC00), i += 2;
    append(out, c);
  }
  return out;
}

std::string plain(const std::string& s) {   // without the marks of XML
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s.compare(i, 9, "<![CDATA[") == 0) {
      const auto e = std::min(s.find("]]>", i), s.size());
      out += s.substr(i + 9, e - i - 9), i = std::min(e + 2, s.size());
      continue;
    }
    const auto e = s[i] == '&' ? s.find(';', i) : std::string::npos;
    if (e == std::string::npos || e - i > 9) {
      out += s[i];
      continue;
    }
    const std::string n = s.substr(i + 1, e - i - 1);
    if (n == "amp") out += '&';
    else if (n == "lt") out += '<';
    else if (n == "gt") out += '>';
    else if (n == "quot") out += '"';
    else if (n == "apos") out += '\'';
    else if (n.size() > 1 && n[0] == '#') append(out, unsigned(std::strtoul(n.c_str() + (n[1] == 'x' ? 2 : 1), nullptr, n[1] == 'x' ? 16 : 10)));
    else out += s.substr(i, e - i + 1);
    i = e;
  }
  return out;
}

struct Reader {
  RhinoKeys r;
  void key(const std::string& name, const std::string& macro) {
    const std::string k = keysFromRhino(name);
    // Without Ctrl or Alt, letters, digits and marks are typing here.
    const std::string last = k.substr(k.rfind('+') + 1);
    static const char* apart[] = {"Home", "End", "PageUp", "PageDown", "Insert", "Delete", "Tab"};
    const bool typing = !has(k, "Ctrl+") && !has(k, "Alt+") && !(last.size() > 1 && last[0] == 'F') && std::find(std::begin(apart), std::end(apart), last) == std::end(apart);
    if (k.empty() || typing) return void(r.unread.push_back(name));
    auto i = std::find_if(r.keys.begin(), r.keys.end(), [&](auto& e) { return e.first == k; });
    if (i != r.keys.end()) i->second = trimmed(macro);
    else r.keys.push_back({k, trimmed(macro)});
  }
  void alias(const std::string& given, const std::string& macro) {
    const std::string n = low(trimmed(given)), m = trimmed(macro);
    if (n.empty() || m.empty() || n.find_first_of(" =;\t") != std::string::npos) return;
    auto i = std::find_if(r.aliases.begin(), r.aliases.end(), [&](auto& e) { return e.first == n; });
    if (i != r.aliases.end()) i->second = m;
    else r.aliases.push_back({n, m});
  }
};

int partOf(const std::string& name) {   // 1 keys, 2 short names
  const std::string n = low(name);
  return has(n, "shortcut") ? 1 : has(n, "alias") ? 2 : 0;
}

void readXml(const std::string& s, Reader& to) {
  // The names of the elements one is in; the part they belong to goes on inside.
  struct Open { std::string tag; int part; std::string key; std::size_t text; bool kids; };
  std::vector<Open> open;
  for (std::size_t i = s.find('<'); i != std::string::npos; i = s.find('<', i)) {
    if (s.compare(i, 4, "<!--") == 0) {
      i = s.find("-->", i);
      if (i == std::string::npos) break;
      continue;
    }
    if (s.compare(i, 9, "<![CDATA[") == 0) {
      i = s.find("]]>", i);
      if (i == std::string::npos) break;
      continue;
    }
    std::size_t e = i + 1;
    for (char quote = 0; e < s.size() && (quote || s[e] != '>'); ++e)
      if (quote ? s[e] == quote : s[e] == '"' || s[e] == '\'') quote = quote ? 0 : s[e];
    if (e >= s.size()) break;
    const std::string tag = s.substr(i + 1, e - i - 1);
    if (tag.empty() || tag[0] == '?' || tag[0] == '!') {
      i = e + 1;
      continue;
    }
    auto give = [&](const Open& o, const std::string& text) {
      if (o.key.empty() || o.kids || !o.part) return;
      o.part == 1 ? to.key(o.key, plain(text)) : to.alias(o.key, plain(text));
    };
    if (tag[0] == '/') {
      if (!open.empty()) give(open.back(), s.substr(open.back().text, i - open.back().text)), open.pop_back();
      i = e + 1;
      continue;
    }
    Open o{tag.substr(0, tag.find_first_of(" \t\r\n/")), open.empty() ? 0 : open.back().part, "", e + 1, false};
    for (const char* what : {"key=", "name="}) {
      const auto k = tag.find(what);
      if (k == std::string::npos || k == 0 || !std::isspace((unsigned char)tag[k - 1])) continue;
      const auto q = k + std::string(what).size();
      if (q < tag.size() && (tag[q] == '"' || tag[q] == '\'')) o.key = plain(tag.substr(q + 1, std::min(tag.find(tag[q], q + 1), tag.size()) - q - 1));
      break;
    }
    if (!open.empty()) open.back().kids = true;
    if (tag.back() == '/') give(o, "");
    else {
      if (const int p = partOf(o.key.empty() ? o.tag : o.key); p && !o.part) o.part = p;
      open.push_back(o);
    }
    i = e + 1;
  }
}

std::string unquoted(std::string s) {
  s = trimmed(s);
  if (s.size() < 2 || s.front() != '"' || s.back() != '"') return s;
  std::string out;
  for (std::size_t i = 1; i + 1 < s.size(); ++i) {
    if (s[i] == '\\' && i + 2 < s.size() && (s[i + 1] == '\\' || s[i + 1] == '"')) ++i;
    out += s[i];
  }
  return out;
}

void readLines(const std::string& s, Reader& to) {
  std::istringstream in(s);
  int part = 0;
  bool sections = false;
  for (std::string l; std::getline(in, l);) {
    l = trimmed(l);
    if (l.empty() || l[0] == '#' || l[0] == ';' || l.compare(0, 2, "//") == 0) continue;
    if (l[0] == '[' && l.back() == ']') {
      sections = true, part = partOf(l);
      continue;
    }
    const auto eq = l.find('=');
    if (sections || (eq != std::string::npos && partOf(l.substr(0, eq)))) {
      if (eq == std::string::npos) continue;
      std::string name = unquoted(l.substr(0, eq));
      int p = part;
      if (const auto cut = name.find_last_of("\\/"); cut != std::string::npos && cut + 1 < name.size())
        if (const int own = partOf(name.substr(0, cut))) p = own, name = name.substr(cut + 1);
      if (p == 1) to.key(name, unquoted(l.substr(eq + 1)));
      if (p == 2) to.alias(name, unquoted(l.substr(eq + 1)));
      continue;
    }
    // "ZE '_Zoom _Extents", "Ctrl + F2<tab>_Line"
    std::string line = l;
    const auto tab = line.find('\t');
    if (tab == std::string::npos)
      for (std::size_t k = line.find('+'); k != std::string::npos && k < 30; k = line.find('+', k + 1)) {
        while (k > 0 && line[k - 1] == ' ') line.erase(--k, 1);
        while (k + 1 < line.size() && line[k + 1] == ' ') line.erase(k + 1, 1);
      }
    const auto cut = tab != std::string::npos ? tab : line.find_first_of(" =");
    if (cut == std::string::npos) continue;
    const std::string name = unquoted(line.substr(0, cut)), macro = unquoted(line.substr(cut + 1));
    if (low(name) == "shortcut" || low(name) == "alias" || low(name) == "key") continue;   // the head of a table
    const std::string k = keysFromRhino(name);
    if (!k.empty() && (k.find('+') != std::string::npos || k.size() > 1)) to.key(name, macro);
    else to.alias(name, macro);
  }
}

}  // namespace

std::string keysFromRhino(const std::string& name) {
  std::string n;
  for (char c : low(name)) if (!std::isspace((unsigned char)c)) n += c;
  bool ctrl = false, shift = false, alt = false;
  for (bool more = true; more;) {
    more = false;
    auto take = [&](const char* word, bool& flag) {
      const std::string w = word;
      if (n.size() <= w.size() || n.compare(0, w.size(), w) != 0) return;
      n.erase(0, w.size());
      if (n.size() > 1 && (n[0] == '+' || n[0] == '|' || n[0] == ',' || n[0] == '_')) n.erase(0, 1);
      flag = more = true;
    };
    for (const char* w : {"control", "ctrl", "maccommand", "command", "cmd"}) if (!more) take(w, ctrl);
    if (!more) take("shift", shift);
    for (const char* w : {"macoption", "option", "alt"}) if (!more) take(w, alt);
  }
  std::string key;
  if (n.size() == 1 && std::isalnum((unsigned char)n[0])) key = std::string(1, char(std::toupper((unsigned char)n[0])));
  else if (n.size() == 2 && (n[0] == 'd' || n[0] == 'n') && std::isdigit((unsigned char)n[1])) key = n.substr(1);
  else if (n.size() > 1 && n.size() < 4 && n[0] == 'f' && std::all_of(n.begin() + 1, n.end(), [](unsigned char c) { return std::isdigit(c); }) && std::atoi(n.c_str() + 1) >= 1 && std::atoi(n.c_str() + 1) <= 12)
    key = "F" + std::to_string(std::atoi(n.c_str() + 1));
  else {
    static const std::pair<const char*, const char*> names[] = {
        {"home", "Home"}, {"end", "End"}, {"pageup", "PageUp"}, {"pgup", "PageUp"}, {"pagedown", "PageDown"}, {"pgdn", "PageDown"}, {"insert", "Insert"}, {"ins", "Insert"},
        {"delete", "Delete"}, {"del", "Delete"}, {"tab", "Tab"}, {".", "Period"}, {"period", "Period"}, {",", "Comma"}, {"comma", "Comma"}, {"/", "Slash"}, {"slash", "Slash"},
        {"\\", "Backslash"}, {"backslash", "Backslash"}, {";", "Semicolon"}, {"semicolon", "Semicolon"}, {"'", "Quote"}, {"quote", "Quote"}, {"apostrophe", "Quote"},
        {"[", "LeftBracket"}, {"openbracket", "LeftBracket"}, {"leftbracket", "LeftBracket"}, {"]", "RightBracket"}, {"closebracket", "RightBracket"}, {"rightbracket", "RightBracket"},
        {"-", "Minus"}, {"minus", "Minus"}, {"=", "Equals"}, {"equal", "Equals"}, {"equals", "Equals"}, {"plus", "Equals"}, {"`", "Backquote"}, {"tilde", "Backquote"}, {"backquote", "Backquote"}, {"grave", "Backquote"}};
    for (auto& [from, to] : names) if (n == from) key = to;
    for (int d = 0; d < 10; ++d) if (n == "number" + std::to_string(d) || n == "digit" + std::to_string(d)) key = std::to_string(d);
  }
  if (key.empty()) return "";
  return std::string(ctrl ? "Ctrl+" : "") + (shift ? "Shift+" : "") + (alt ? "Alt+" : "") + key;
}

RhinoKeys readRhinoKeys(const std::string& file) {
  const std::string s = utf8(file);
  Reader r;
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first != std::string::npos && s[first] == '<') readXml(s, r);
  else readLines(s, r);
  return std::move(r.r);
}

namespace {
// Window commands whose options are words that may be commands too ("_CPlane _World _Top",
// "_SetView _World _Perspective"): how many words belong to the command after those given.
int wordsOf(const std::string& given) {
  static const std::pair<const char*, int> k[] = {
      {"setview", 1}, {"setview world", 2}, {"setview cplane", 2}, {"cplane", 1}, {"cplane world", 2}, {"optionspage", 1}, {"documentpropertiespage", 1},
      {"setdisplaymode", 1}, {"setmaximizedviewport", 1}, {"setactiveviewport", 1}, {"zoom", 1}, {"zoom all", 2}, {"zoom factor", 2}, {"pan", 1}, {"zoomlens", 1}, {"tiltview", 1},
      {"rotateview", 1}, {"rotatecamera", 1}, {"viewportproperties", 1}, {"viewportproperties projection", 2}, {"autoaligncplane", 1}, {"autoaligncplane mode", 2}, {"gumballalignment", 1}, {"printdisplay", 1}};
  for (auto& [w, n] : k) if (given == w) return n;
  return 0;
}
}  // namespace

Translated fromRhinoMacro(const std::string& macro, const KnownCommand& known) {
  Translated out;
  const std::string all = low(macro);
  if (has(all, "runscript") || has(all, "runpythonscript") || all.find('(') != std::string::npos) return {trimmed(macro), "a script"};
  std::vector<std::string> steps;
  std::string now;
  auto push = [&] { if (!now.empty()) steps.push_back(now), now.clear(); };
  auto head = [](const std::string& s) { return s.substr(0, s.find(' ')); };
  bool first = true, settled = false;   // settled: the last step has said all it takes
  // "_Rectangle_Center": a name nobody has, but the words in it are.
  std::string text = macro;
  for (std::size_t i = 1; i + 1 < text.size(); ++i)
    if (text[i] == '_' && std::isalnum((unsigned char)text[i - 1]) && std::isalpha((unsigned char)text[i + 1])) {
      const auto a = text.find_last_of(" \t!'_-", i - 1) + 1;
      if (known(text.substr(a, i - a)) && !known(text.substr(a, text.find(' ', i) - a))) text.insert(i, " ");
    }
  std::istringstream in(text);
  for (std::string w; in >> w;) {
    while (!w.empty() && (w[0] == '!' || w[0] == '\'')) w.erase(0, 1);
    const bool command = !w.empty() && (w[0] == '_' || (w[0] == '-' && w.size() > 1 && !std::isdigit((unsigned char)w[1]) && w[1] != '.'));   // written as a name, not as something typed
    while (command && w.size() > 1 && (w[0] == '_' || w[0] == '-')) w.erase(0, 1);
    if (const auto e = w.find("=_"); e != std::string::npos) w.erase(e + 1, 1);
    if (w.empty() || w == "_") continue;
    const std::string l = low(w);
    if (l == "enter" || l == "enterend") {
      if (now.empty() && settled) continue;
      push(), steps.push_back("Enter");
      continue;
    }
    if (l == "pause" || l == "multipause") {
      if (!now.empty()) now += " Pause", push();
      else if (l == "pause") steps.push_back("Pause");
      if (l == "multipause") steps.push_back("MultiPause");
      continue;
    }
    if (l == "cancel" && now.empty()) continue;
    if (l == "viewport=active" || l == "noecho" || l == "echo") continue;
    int kind = w.find('=') == std::string::npos ? known(w) : 0;
    if (kind == 3 && !first) kind = 0;                  // "_C" is an option there, not a short name
    if (const int takes = now.empty() ? 0 : wordsOf(low(now)); takes) {
      if (l.rfind("mode=", 0) == 0) w = w.substr(5);
      if (low(now) == "printdisplay" && l == "state") continue;
      now += " " + w;
      if (int(std::count(now.begin(), now.end(), ' ')) >= wordsOf(low(now)) ) push(), settled = true;
      continue;
    }
    settled = false;
    if (first || (now.empty() && kind && command)) {
      now = w;
      if (first && !kind) out.missing = w;
      first = false;
    } else if (now.empty()) {
      steps.push_back(w);                               // an answer to the command that waits
    } else if (command && kind && known(head(now)) == 2) {
      push(), now = w;
    } else {
      if (low(head(now)) == "setdisplaymode" && l.rfind("mode=", 0) == 0) w = w.substr(5);
      now += " " + w;
    }
  }
  push();
  // Enter after a command that asks for nothing does nothing.
  while (steps.size() > 1 && steps.back() == "Enter" && known(head(steps[steps.size() - 2])) == 2) steps.pop_back();
  for (auto& s : steps) out.line += (out.line.empty() ? "" : "; ") + s;
  return out;
}

}  // namespace ak::app
