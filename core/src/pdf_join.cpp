#include <akriti/pdf_join.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace ak::pdf {
namespace {

[[noreturn]] void fail(const char* why) { throw std::runtime_error(why); }
constexpr const char* kBroken = "the PDF is cut short or damaged";

bool space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }
bool delimiter(char c) { return space(c) || std::strchr("()<>[]{}/%", c); }

// Reads PDF syntax in `s` from `at`.
struct Scan {
  const std::string& s;
  std::size_t at = 0;
  int depth = 0;

  bool end() const { return at >= s.size(); }
  void skipSpace() {
    while (!end()) {
      if (space(s[at])) ++at;
      else if (s[at] == '%')
        while (!end() && s[at] != '\n' && s[at] != '\r') ++at;
      else break;
    }
  }
  bool starts(const char* t) const { return s.compare(at, std::strlen(t), t) == 0; }
  std::string word() {
    skipSpace();
    const std::size_t from = at;
    while (!end() && !delimiter(s[at])) ++at;
    return s.substr(from, at - from);
  }
  long long number() {
    const std::string w = word();
    if (w.empty() || (!std::isdigit((unsigned char)w[0]) && w[0] != '-' && w[0] != '+')) fail(kBroken);
    return std::atoll(w.c_str());
  }
  // Past one value. Each "n g R" met on the way goes to `ref(from, to, n)`.
  template <class F>
  void value(F&& ref) {
    skipSpace();
    if (end() || ++depth > 200) fail(kBroken);
    const char c = s[at];
    if (starts("<<") || c == '[') {
      const bool dict = c != '[';
      at += dict ? 2 : 1;
      for (;;) {
        skipSpace();
        if (end()) fail(kBroken);
        if (dict ? starts(">>") : s[at] == ']') break;
        value(ref);
      }
      at += dict ? 2 : 1;
    } else if (c == '(') {
      int open = 0;
      do {
        if (end()) fail(kBroken);
        if (s[at] == '\\') ++at;
        else if (s[at] == '(') ++open;
        else if (s[at] == ')') --open;
        ++at;
      } while (open > 0);
    } else if (c == '<') {
      while (!end() && s[at] != '>') ++at;
      if (end()) fail(kBroken);
      ++at;
    } else if (c == '/') {
      ++at;
      while (!end() && !delimiter(s[at])) ++at;
    } else {
      const std::size_t from = at;
      const std::string w = word();
      if (w.empty()) fail(kBroken);
      // "12 0 R" is one value.
      if (w.find_first_not_of("0123456789") == std::string::npos) {
        const std::size_t after = at;
        const std::string g = word();
        if (!g.empty() && g.find_first_not_of("0123456789") == std::string::npos && word() == "R") ref(from, at, std::atoi(w.c_str()));
        else at = after;
      }
    }
    --depth;
  }
  void value() {
    value([](std::size_t, std::size_t, int) {});
  }
};

// The keys of a dictionary, each with its value as written.
std::map<std::string, std::string> entries(const std::string& dict) {
  std::map<std::string, std::string> out;
  Scan p{dict};
  p.skipSpace();
  if (!p.starts("<<")) return out;
  p.at += 2;
  for (;;) {
    p.skipSpace();
    if (p.end()) fail(kBroken);
    if (p.starts(">>")) return out;
    if (dict[p.at] != '/') fail(kBroken);
    ++p.at;
    const std::string key = p.word();
    p.skipSpace();
    const std::size_t from = p.at;
    p.value();
    out[key] = dict.substr(from, p.at - from);
  }
}

std::vector<int> refsIn(const std::string& value) {
  std::vector<int> out;
  Scan p{value};
  p.value([&](std::size_t, std::size_t, int n) { out.push_back(n); });
  return out;
}

// The same value with every reference renumbered; one to an object that is not carried over is null.
std::string renumbered(const std::string& value, const std::map<int, int>& to) {
  std::string out;
  std::size_t done = 0;
  Scan p{value};
  p.value([&](std::size_t from, std::size_t until, int n) {
    out.append(value, done, from - done);
    const auto it = to.find(n);
    out += it == to.end() ? std::string("null") : std::to_string(it->second) + " 0 R";
    done = until;
  });
  out.append(value, done, std::string::npos);
  return out;
}

struct Object {
  std::string head;     // the value: a dictionary, an array, a number ...
  std::string stream;   // "stream ... endstream" as written, or empty
};

struct File {
  const std::string& s;
  std::map<int, std::size_t> at;
  std::map<int, Object> read;
  std::string root;

  explicit File(const std::string& bytes) : s(bytes) {
    if (s.compare(0, 5, "%PDF-") != 0) fail("it is not a PDF");
    const std::size_t x = s.rfind("startxref");
    if (x == std::string::npos) fail(kBroken);
    Scan p{s, x + 9};
    long long table = p.number();
    std::set<long long> seen;
    while (table >= 0) {
      if (table >= (long long)s.size() || !seen.insert(table).second) fail(kBroken);
      Scan t{s, std::size_t(table)};
      if (t.word() != "xref") fail("it is a kind of PDF that cannot be joined (compressed table of objects)");
      for (;;) {
        const std::string w = t.word();
        if (w == "trailer") break;
        if (w.empty()) fail(kBroken);
        const int first = std::atoi(w.c_str());
        const long long count = t.number();
        if (count < 0 || count > (long long)s.size()) fail(kBroken);
        for (int i = 0; i < count; ++i) {
          const long long where = t.number();
          t.number();
          if (t.word() == "n" && where > 0 && where < (long long)s.size()) at.emplace(first + i, std::size_t(where));   // the newest table wins
        }
      }
      t.skipSpace();
      const std::size_t from = t.at;
      t.value();
      auto trailer = entries(s.substr(from, t.at - from));
      if (trailer.count("Encrypt")) fail("it is locked with a password");
      if (root.empty()) root = trailer["Root"];
      table = trailer.count("Prev") ? std::atoll(trailer["Prev"].c_str()) : -1;
    }
  }

  const Object& object(int n) {
    if (auto it = read.find(n); it != read.end()) return it->second;
    const auto where = at.find(n);
    if (where == at.end()) fail(kBroken);
    Scan p{s, where->second};
    p.number(), p.number();
    if (p.word() != "obj") fail(kBroken);
    p.skipSpace();
    const std::size_t from = p.at;
    p.value();
    Object o;
    o.head = s.substr(from, p.at - from);
    p.skipSpace();
    if (p.starts("stream")) {
      const std::size_t begin = p.at;
      p.at += 6;
      if (p.starts("\r")) ++p.at;
      if (p.starts("\n")) ++p.at;
      auto d = entries(o.head);
      std::string length = d["Length"];
      if (const auto r = length.empty() ? std::vector<int>{} : refsIn(length); !r.empty()) {
        if (r[0] == n) fail(kBroken);
        length = object(r[0]).head;
      }
      const long long len = std::atoll(length.c_str());
      if (len < 0 || len > (long long)(s.size() - p.at)) fail(kBroken);
      p.at += std::size_t(len);
      p.skipSpace();
      if (!p.starts("endstream")) fail(kBroken);
      o.stream = s.substr(begin, p.at + 9 - begin);
    }
    return read[n] = std::move(o);
  }

  // A value, or the object it points at.
  std::string resolve(const std::string& value) {
    Scan p{value};
    int to = -1;
    if (!value.empty()) p.value([&](std::size_t from, std::size_t, int n) {
      if (from == 0) to = n;
    });
    return to >= 0 && value.back() == 'R' ? object(to).head : value;
  }

  // The pages in order, each with the dictionary it ends up with: what it takes from the
  // tree above it written on the page itself. The tree's own objects go to `tree`.
  std::vector<std::pair<int, std::map<std::string, std::string>>> pages(std::set<int>& tree) {
    std::vector<std::pair<int, std::map<std::string, std::string>>> out;
    const auto top = refsIn(entries(resolve(root))["Pages"]);
    if (top.empty()) fail(kBroken);
    walk(top[0], {}, tree, out, 0);
    return out;
  }
  void walk(int n, std::map<std::string, std::string> taken, std::set<int>& tree,
            std::vector<std::pair<int, std::map<std::string, std::string>>>& out, int depth) {
    if (depth > 64 || out.size() > 100000) fail(kBroken);
    auto d = entries(object(n).head);
    if (!d.count("Kids")) {
      for (auto& [k, v] : taken) d.emplace(k, v);
      d.erase("Parent");
      out.emplace_back(n, std::move(d));
      return;
    }
    if (!tree.insert(n).second) fail(kBroken);
    for (const char* k : {"MediaBox", "CropBox", "Resources", "Rotate"})
      if (d.count(k)) taken[k] = d[k];
    for (int kid : refsIn(resolve(d["Kids"]))) walk(kid, taken, tree, out, depth + 1);
  }
};

std::string title16(const std::string& utf8) {
  std::string out = "<FEFF";
  auto put = [&](std::uint32_t u) {
    char b[8];
    std::snprintf(b, sizeof b, "%04X", unsigned(u));
    out += b;
  };
  for (std::size_t i = 0; i < utf8.size();) {
    const unsigned char c = utf8[i++];
    std::uint32_t u = c;
    const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more) u = c & (0x3F >> more);
    for (int k = 0; k < more && i < utf8.size(); ++k) u = (u << 6) | (utf8[i++] & 0x3F);
    if (u > 0xFFFF) u -= 0x10000, put(0xD800 + (u >> 10)), put(0xDC00 + (u & 0x3FF));
    else put(u);
  }
  return out + ">";
}

std::string dictionary(const std::map<std::string, std::string>& d) {
  std::string out = "<<";
  for (auto& [k, v] : d) out += " /" + k + " " + v;
  return out + " >>";
}

std::string ref(int n) { return std::to_string(n) + " 0 R"; }

}  // namespace

std::string join(const std::vector<Part>& parts) {
  std::vector<std::string> body(2);   // 1 the catalog, 2 the page tree
  std::string kids, layers, version = "1.4";
  std::vector<std::pair<std::string, int>> marks;   // title, page
  int count = 0;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    try {
      File f(parts[i].bytes);
      if (parts[i].bytes.size() > 8) version = std::max(version, parts[i].bytes.substr(5, 3));
      std::set<int> tree;
      auto pages = f.pages(tree);
      if (pages.empty()) fail("it has no pages");

      std::map<int, std::map<std::string, std::string>> page;
      std::map<int, int> to;
      for (int n : tree) to[n] = 2;
      std::vector<int> wanted;
      auto want = [&](const std::string& value) {
        for (int n : refsIn(value))
          if (!to.count(n) && f.at.count(n)) {
            to[n] = int(body.size()) + 1, body.emplace_back();
            wanted.push_back(n);
          }
      };
      for (auto& [n, d] : pages) {
        if (!to.count(n)) to[n] = int(body.size()) + 1, body.emplace_back();
        page[n] = d;
      }
      // Layer switches live in the catalog, which is not copied.
      std::vector<int> switches;
      auto catalog = entries(f.resolve(f.root));
      if (catalog.count("OCProperties")) {
        auto oc = entries(f.resolve(catalog["OCProperties"]));
        if (oc.count("OCGs")) {
          switches = refsIn(f.resolve(oc["OCGs"]));
          want(f.resolve(oc["OCGs"]));
        }
      }
      for (auto& [n, d] : page) want(dictionary(d));
      for (std::size_t k = 0; k < wanted.size(); ++k)
        if (!page.count(wanted[k])) want(f.object(wanted[k]).head);

      for (int n : wanted)
        if (!page.count(n)) {
          const Object& o = f.object(n);
          body[std::size_t(to[n] - 1)] = renumbered(o.head, to) + (o.stream.empty() ? "" : "\n" + o.stream);
        }
      for (auto& [n, d] : pages) {
        std::string out = "<<";
        for (auto& [k, v] : page[n]) out += " /" + k + " " + renumbered(v, to);
        body[std::size_t(to[n] - 1)] = out + " /Parent 2 0 R >>";
        kids += ref(to[n]) + " ";
        ++count;
      }
      for (int n : switches)
        if (to.count(n)) layers += ref(to[n]) + " ";
      if (!parts[i].title.empty()) marks.emplace_back(parts[i].title, to[pages.front().first]);
    } catch (const std::exception& e) {
      const std::string name = parts[i].title.empty() ? "part " + std::to_string(i + 1) : parts[i].title;
      throw std::runtime_error(name + ": " + e.what());
    }
  }
  if (!count) throw std::runtime_error("there are no pages to join");

  body[1] = "<< /Type /Pages /Count " + std::to_string(count) + " /Kids [ " + kids + "] >>";
  std::string catalog = "<< /Type /Catalog /Pages 2 0 R /ViewerPreferences << /PrintScaling /None /PickTrayByPDFSize true >>";
  if (!marks.empty()) {
    const int outlines = int(body.size()) + 1;
    body.resize(body.size() + 1 + marks.size());
    body[std::size_t(outlines - 1)] = "<< /Type /Outlines /First " + ref(outlines + 1) + " /Last " + ref(outlines + int(marks.size())) +
                                      " /Count " + std::to_string(marks.size()) + " >>";
    for (std::size_t i = 0; i < marks.size(); ++i) {
      const int me = outlines + 1 + int(i);
      body[std::size_t(me - 1)] = "<< /Title " + title16(marks[i].first) + " /Parent " + ref(outlines) + (i ? " /Prev " + ref(me - 1) : "") +
                                  (i + 1 < marks.size() ? " /Next " + ref(me + 1) : "") + " /Dest [" + ref(marks[i].second) + " /Fit] >>";
    }
    catalog += " /Outlines " + ref(outlines) + (count > 1 ? " /PageMode /UseOutlines" : "");
  }
  if (!layers.empty()) {
    catalog += " /OCProperties << /OCGs [ " + layers + "] /D << /Order [ " + layers + "] /ON [ " + layers + "] >> >>";
    version = std::max(version, std::string("1.5"));
  }
  body[0] = catalog + " >>";

  std::string o = "%PDF-" + version + "\n%\xE2\xE3\xCF\xD3\n";
  std::vector<std::size_t> at;
  for (std::size_t i = 0; i < body.size(); ++i) {
    at.push_back(o.size());
    o += std::to_string(i + 1) + " 0 obj\n" + body[i] + "\nendobj\n";
  }
  const std::size_t xref = o.size();
  o += "xref\n0 " + std::to_string(at.size() + 1) + "\n0000000000 65535 f \n";
  for (auto a : at) {
    char b[24];
    std::snprintf(b, sizeof b, "%010zu 00000 n \n", a);
    o += b;
  }
  return o + "trailer\n<< /Size " + std::to_string(at.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
}

std::vector<Size> pageSizes(const std::string& bytes) {
  File f(bytes);
  std::set<int> tree;
  std::vector<Size> out;
  for (auto& [n, d] : f.pages(tree)) {
    const std::string box = f.resolve(d["MediaBox"]);
    double v[4] = {};
    if (std::sscanf(box.c_str(), " [ %lf %lf %lf %lf", &v[0], &v[1], &v[2], &v[3]) != 4) fail(kBroken);
    const double unit = d.count("UserUnit") ? std::atof(d["UserUnit"].c_str()) : 1;
    out.push_back({(v[2] - v[0]) * unit, (v[3] - v[1]) * unit});
  }
  return out;
}

}  // namespace ak::pdf
