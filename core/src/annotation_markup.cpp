// Akriti core: words that look different within one text: <b>bold</b>, <i>italic</i>, <u>underlined</u>
// and stacked figures, [[1/2]].
#include "annotation_internal.hpp"

namespace ak::annotation {

namespace {
struct Tag {
  const char* name;
  int look;
  bool on;
};
constexpr Tag kTags[] = {{"<b>", 1, true}, {"</b>", 1, false}, {"<i>", 2, true}, {"</i>", 2, false}, {"<u>", 4, true}, {"</u>", 4, false}};

const Tag* tagAt(const std::string& s, std::size_t p) {
  for (auto& t : kTags) {
    const std::string n = t.name;
    if (s.size() - p < n.size()) continue;
    bool same = true;
    for (std::size_t i = 0; i < n.size(); ++i) same &= std::tolower((unsigned char)s[p + i]) == n[i];
    if (same) return &t;
  }
  return nullptr;
}
// "[[1/2]]" at p: where the stroke and the end are.
bool stackAt(const std::string& s, std::size_t p, std::size_t& stroke, std::size_t& end) {
  if (s.compare(p, 2, "[[") != 0) return false;
  end = s.find("]]", p);
  if (end == std::string::npos || s.find('\n', p) < end) return false;
  stroke = s.find('/', p);
  return stroke != std::string::npos && stroke < end && stroke > p + 2 && stroke + 1 < end;
}
}  // namespace

bool hasMarkup(const std::string& s) {
  std::size_t a, b;
  for (std::size_t p = 0; p < s.size(); ++p)
    if ((s[p] == '<' && tagAt(s, p)) || (s[p] == '[' && stackAt(s, p, a, b))) return true;
  return false;
}

std::vector<Bit> bits(const std::string& s, int& look) {
  std::vector<Bit> out;
  std::string cur;
  auto put = [&] {
    if (!cur.empty()) out.push_back({cur, "", look});
    cur.clear();
  };
  for (std::size_t p = 0; p < s.size();) {
    std::size_t stroke, end;
    if (s[p] == '<')
      if (auto* t = tagAt(s, p)) {
        put();
        look = t->on ? look | t->look : look & ~t->look;
        p += std::string(t->name).size();
        continue;
      }
    if (s[p] == '[' && stackAt(s, p, stroke, end)) {
      put();
      out.push_back({s.substr(p + 2, stroke - p - 2), s.substr(stroke + 1, end - stroke - 1), look});
      p = end + 2;
      continue;
    }
    cur += s[p++];
  }
  put();
  return out;
}

std::string words(const std::vector<Bit>& line) {
  std::string out;
  for (auto& b : line) {
    if (!b.lower.empty() && !out.empty() && std::isdigit((unsigned char)out.back())) out += ' ';
    out += b.lower.empty() ? b.text : b.text + "/" + b.lower;
  }
  return out;
}

std::string stacked(const std::string& s) {
  std::string out;
  for (std::size_t p = 0; p < s.size();) {
    const auto digit = [&](std::size_t q) { return q < s.size() && std::isdigit((unsigned char)s[q]); };
    std::size_t e = p;
    while (digit(e)) ++e;
    if (e > p && e < s.size() && s[e] == '/' && digit(e + 1)) {
      std::size_t f = e + 1;
      while (digit(f)) ++f;
      if (out.size() > 1 && out.back() == ' ' && std::isdigit((unsigned char)out[out.size() - 2])) out.pop_back();   // 5 1/4
      out += "[[" + s.substr(p, f - p) + "]]";
      p = f;
    } else if (e > p) {
      out += s.substr(p, e - p), p = e;
    } else {
      out += s[p++];
    }
  }
  return out;
}

std::optional<Annotation> turnedOver(const Annotation& a, bool upsideDown) {
  if (a.runs.empty() || !on(a, "ReadsFromBehind")) return std::nullopt;
  // The same box, read from the other side: every line starts where it ended.
  Annotation b = a;
  const auto q = textBox(a);
  const Vec3 x = a.runs[0].dir.normalized(), mid = (q[0] + q[1]) * 0.5;
  if (upsideDown) {
    const Vec3 y = a.plane.normal().cross(x).normalized(), c = (q[0] + q[3]) * 0.5;
    for (auto& r : b.runs) r.at = r.at - y * (2 * (r.at - c).dot(y));
    b.plane.yAxis = -b.plane.yAxis;
    return b;
  }
  for (auto& r : b.runs) {
    r.at = r.at - x * (2 * (r.at - mid).dot(x));
    r.dir = -r.dir;
  }
  b.plane.xAxis = -b.plane.xAxis;
  return b;
}

std::optional<Annotation> facing(const Annotation& a, const Vec3& right, const Vec3& up) {
  if (a.runs.empty() || a.points.empty() || a.kind == "Table" || !on(a, "FaceView")) return std::nullopt;
  Annotation b = a;
  // Text turns about the point it was placed at, that of a dimension or leader about its own middle.
  const auto q = textBox(a);
  const Vec3 x = a.runs[0].dir.normalized(), y = a.plane.normal().cross(x).normalized(), c = a.kind == "Text" ? a.points[0] : (q[0] + q[2]) * 0.5;
  const auto turn = [&](const Vec3& p) { return c + right * (p - c).dot(x) + up * (p - c).dot(y); };
  for (auto& r : b.runs) r.at = turn(r.at), r.dir = right;
  for (auto& f : b.fills)
    if (f.mask)
      for (auto& p : f.loop) p = turn(p);
  b.plane.xAxis = right, b.plane.yAxis = up;
  return b;
}

}  // namespace ak::annotation
