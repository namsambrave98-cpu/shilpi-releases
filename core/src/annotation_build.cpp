// Akriti core: dimensions, text, leaders and tables worked out as lines, letters and arrowheads.
#include "annotation_internal.hpp"

#include <akriti/draft/text.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/hatching.hpp>
#include <akriti/modelling.hpp>

#include "occt_util.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRep_Builder.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace ak {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kTol = 1e-6;

std::string low(std::string s) {
  std::erase_if(s, [](unsigned char c) { return c == ' ' || c == '-' || c == '_'; });
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

// The font file of a family in bold or italic. `lean` is set when there is no italic one.
std::string fileOf(const Annotation& a, bool& lean, int look = 0) {
  static const std::map<std::string, std::string> files = [] {
    std::map<std::string, std::string> m;
    for (auto& f : draft::fontNames()) m[low(f.substr(0, f.rfind('.')))] = f;
    return m;
  }();
  std::string family = annotation::value(a, "Font");
  const bool bold = (look & 1) || annotation::on(a, "Bold"), italic = (look & 2) || annotation::on(a, "Italic");
  lean = italic;
  if (!bold && !italic) return family;
  std::string base = low(family);
  static const std::pair<const char*, const char*> shortNames[] = {{"arial", "arial"}, {"timesnewroman", "times"}, {"couriernew", "cour"}, {"trebuchetms", "trebuc"}, {"liberationsansregular", "liberationsans"}};
  std::vector<std::string> bases{base};
  for (auto& [f, s] : shortNames)
    if (base == f) bases.push_back(s);
  if (base == "arial") bases.push_back("liberationsans");
  auto pick = [&](std::initializer_list<const char*> ends) -> const std::string* {
    for (auto& b : bases)
      for (auto* e : ends)
        if (auto it = files.find(b + e); it != files.end()) return &it->second;
    return nullptr;
  };
  if (bold && italic)
    if (auto* f = pick({"bolditalic", "bi", "z", "boldoblique"})) return lean = false, *f;
  if (italic && !bold)
    if (auto* f = pick({"italic", "i", "oblique"})) return lean = false, *f;
  if (bold) {
    if (auto* f = pick({"bold", "bd", "b"})) return *f;
    // A family this computer does not have is drawn in a stand-in: keep that one bold.
    if (!draft::fontThere(family))
      for (auto* k : {"arialbd", "liberationsansbold", "dejavusansbold"})
        if (auto it = files.find(k); it != files.end()) return it->second;
  }
  return family;
}
const draft::Font& fontOf(const Annotation& a, bool& lean, int look = 0) { return draft::fontNamed(fileOf(a, lean, look)); }
double widthIn(const draft::Font& f, const std::string& s) {
  double w = 0;
  for (char32_t c : draft::decode(s)) w += f.advance(c);
  return w;
}
}  // namespace

namespace annotation {

// ---- letters --------------------------------------------------------------------------------------

std::string fontFile(const Annotation& a, bool& lean) { return fileOf(a, lean); }

// A drafting text style can make its letters narrower or wider.
static double stretch(const Annotation& a) {
  auto it = a.styled.find("WidthFactor");
  return it == a.styled.end() ? 1 : std::strtod(it->second.c_str(), nullptr);
}

double textWidth(const Annotation& a, const std::string& s, int look) {
  bool lean = false;
  return widthIn(fontOf(a, lean, look), s) * stretch(a);
}

bool plainFont(const Annotation& a) {
  if (on(a, "Bold") || on(a, "Italic")) return false;
  for (auto& r : a.runs)
    if (r.look) return false;
  auto f = low(value(a, "Font"));
  return f == "arial" || f == "helvetica" || f == "liberationsans" || f == "arial.ttf";
}

Letters letters(const Annotation& a, int detail, int only) {
  Letters out;
  const Vec3 n = a.plane.normal();
  for (int r = 0; r < int(a.runs.size()); ++r) {
    if (only >= 0 && r != only) continue;
    auto& run = a.runs[std::size_t(r)];
    bool lean = false;
    auto& font = fontOf(a, lean, run.look);
    const double slope = lean ? std::tan(12 * kPi / 180) : 0;
    Vec3 x = run.dir.normalized() * run.height, y = n.cross(run.dir).normalized() * run.height;
    double pen = run.align < 0 ? 0 : -widthIn(font, run.text) * (run.align == 0 ? 0.5 : 1.0);
    auto at = [&](const draft::P2& p) { return run.at + x * (pen + p.x + p.y * slope) + y * p.y; };
    for (char32_t c : draft::decode(run.text)) {
      if (font.stroke()) {
        for (auto& s : font.strokes(c, detail)) {
          std::vector<Vec3> path;
          for (auto& p : s) path.push_back(at(p));
          if (path.size() > 1) out.strokes.push_back(std::move(path));
        }
      } else {
        for (auto& q : font.fill(c, detail)) out.fills.push_back({at(q[0]), at(q[1]), at(q[2]), at(q[3])});
      }
      pen += font.advance(c);
    }
  }
  return out;
}

std::array<Vec3, 4> textBox(const Annotation& a) {
  if (a.runs.empty()) return {a.textPoint, a.textPoint, a.textPoint, a.textPoint};
  const Vec3 x = a.runs[0].dir.normalized(), y = a.plane.normal().cross(x).normalized(), o = a.runs[0].at;
  double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
  for (auto& r : a.runs) {
    double w = textWidth(a, r.text, r.look) * r.height, u = (r.at - o).dot(x) - (r.align < 0 ? 0 : r.align == 0 ? w / 2 : w), v = (r.at - o).dot(y);
    x0 = std::min(x0, u), x1 = std::max(x1, u + w), y0 = std::min(y0, v), y1 = std::max(y1, v + r.height);
  }
  auto at = [&](double u, double v) { return o + x * u + y * v; };
  return {at(x0, y0), at(x1, y0), at(x1, y1), at(x0, y1)};
}

TopoDS_Shape outlines(const Annotation& a, bool faces) {
  BRep_Builder b;
  TopoDS_Compound c;
  b.MakeCompound(c);
  const Vec3 n = a.plane.normal();
  for (auto& run : a.runs) {
    bool lean = false;
    auto& font = fontOf(a, lean, run.look);
    const double slope = lean ? std::tan(12 * kPi / 180) : 0;
    Vec3 x = run.dir.normalized() * run.height, y = n.cross(run.dir).normalized() * run.height;
    double pen = run.align < 0 ? 0 : -widthIn(font, run.text) * (run.align == 0 ? 0.5 : 1.0);
    auto wire = [&](const std::vector<draft::P2>& l, bool closed) -> TopoDS_Shape {
      BRepBuilderAPI_MakePolygon poly;
      Vec3 last;
      int k = 0;
      auto at = [&](const draft::P2& p) { return run.at + x * (pen + p.x + p.y * slope) + y * p.y; };
      for (auto& p : l) {
        Vec3 q = at(p);
        if (k && (q - last).length() < 1e-7) continue;
        if (closed && k > 2 && (q - at(l[0])).length() < 1e-7) continue;
        poly.Add(occ::P(q)), last = q, ++k;
      }
      if (closed && k > 2) poly.Close();
      return poly.IsDone() && (!closed || k > 2) ? TopoDS_Shape(poly.Wire()) : TopoDS_Shape();
    };
    for (char32_t ch : draft::decode(run.text)) {
      if (font.stroke()) {
        for (auto& s : font.strokes(ch, 2))
          if (auto w = wire(s, false); !w.IsNull()) b.Add(c, w);
      } else {
        std::vector<TopoDS_Shape> loops;
        for (auto& l : font.outline(ch, 2))
          if (auto w = wire(l, true); !w.IsNull()) loops.push_back(w);
        if (!faces)
          for (auto& w : loops) b.Add(c, w);
        else if (!loops.empty())
          for (auto& f : hatching::region(loops)) b.Add(c, f);
      }
      pen += font.advance(ch);
    }
  }
  return c;
}

// ---- arrowheads --------------------------------------------------------------------------------------

const std::vector<std::string>& arrowNames() {
  static const std::vector<std::string> n{"Triangle", "ShortTriangle", "LongTriangle", "OpenArrow", "OpenTriangle", "Tick", "Dot", "OpenDot", "Rectangle", "None"};
  return n;
}

double arrow(const std::string& name, const Vec3& tip, const Vec3& dir, const Vec3& normal, double size,
             std::vector<std::vector<Vec3>>& fills, std::vector<std::vector<Vec3>>& lines) {
  if (name == "None" || size <= 0) return 0;
  const Vec3 d = dir.normalized(), p = normal.cross(d).normalized();
  auto at = [&](double back, double side) { return tip - d * (back * size) + p * (side * size); };
  auto round = [&](double r, const Vec3& c) {
    std::vector<Vec3> l;
    for (int i = 0; i < 24; ++i) l.push_back(c + d * (r * std::cos(i * kPi / 12)) + p * (r * std::sin(i * kPi / 12)));
    return l;
  };
  if (name == "Triangle") return fills.push_back({at(0, 0), at(1, 0.18), at(1, -0.18)}), size;
  if (name == "ShortTriangle") return fills.push_back({at(0, 0), at(1, 0.32), at(1, -0.32)}), size;
  if (name == "LongTriangle") return fills.push_back({at(0, 0), at(1, 0.1), at(1, -0.1)}), size;
  if (name == "OpenArrow") return lines.push_back({at(1, 0.32), at(0, 0), at(1, -0.32)}), 0;
  if (name == "OpenTriangle") return lines.push_back({at(0, 0), at(1, 0.18), at(1, -0.18), at(0, 0)}), size;
  if (name == "Tick") return lines.push_back({at(0.5, -0.5), at(-0.5, 0.5)}), 0;
  if (name == "Dot") return fills.push_back(round(size * 0.25, tip)), 0;
  if (name == "OpenDot") {
    auto l = round(size * 0.25, tip);
    l.push_back(l.front());
    return lines.push_back(l), size * 0.25;
  }
  if (name == "Rectangle") return fills.push_back({at(0, 0.18), at(1, 0.18), at(1, -0.18), at(0, -0.18)}), size;
  return 0;
}

}  // namespace annotation

namespace drafting {
using annotation::number;
using annotation::on;
using annotation::value;

namespace {

Vec3 inPlane(const Plane& pl, const Vec3& v) {
  Vec3 n = pl.normal();
  return v - n * v.dot(n);
}
Vec3 project(const Plane& pl, const Vec3& p) { return p - pl.normal() * (p - pl.origin).dot(pl.normal()); }

// Make text read left to right, or bottom to top when vertical.
Vec3 readable(const Plane& pl, Vec3 dir) {
  double u = dir.dot(pl.xAxis), v = dir.dot(pl.yAxis), l = std::max(dir.length(), 1e-300);
  if (u / l < -1e-6 || (std::abs(u / l) <= 1e-6 && v < 0)) dir = -dir;
  return dir.normalized();
}
// Counter-clockwise from a to b about n, 0 to 360.
double ccw(const Vec3& a, const Vec3& b, const Vec3& n) {
  double t = std::atan2(a.cross(b).dot(n), a.dot(b)) * 180 / kPi;
  return t < 0 ? t + 360 : t;
}
Vec3 turned(const Vec3& v, const Vec3& n, double deg) {
  double t = deg * kPi / 180;
  return v * std::cos(t) + n.cross(v) * std::sin(t);
}

// Part of a line that looks different from the rest; x from the start of the line, y over the baseline.
struct Span {
  std::string text;
  int look = 0;
  double x = 0, y = 0, h = 0;
};
struct Line {
  std::string main, upper, lower;   // upper and lower: small figures stacked after the main ones
  double w = 0;
  std::vector<Span> spans;          // when not empty: how `main` is drawn
  std::vector<std::array<double, 3>> bars;  // from x to x at y: under words, and between stacked figures
};
struct Block {
  std::vector<Line> lines;
  double w = 0, h = 0;              // of capitals: from the last baseline to the top of the first line
};

struct Sketch {
  Annotation& a;
  Plane& pl;
  Vec3 n;
  double k, h, spacing, gap;
  std::vector<Stroke> out;

  explicit Sketch(Annotation& an) : a(an), pl(an.plane) {
    pl.xAxis = pl.xAxis.normalized();
    pl.yAxis = (pl.yAxis - pl.xAxis * pl.yAxis.dot(pl.xAxis)).normalized();
    n = pl.normal();
    k = number(a, "ModelScale") / annotation::sizeMm(a), h = number(a, "TextHeight") * k, spacing = number(a, "LineSpacing"), gap = number(a, "TextGap") * k;
    a.height = h;
    a.runs.clear();
    a.fills.clear();
  }
  double size(const char* key) const { return number(a, key) * k; }

  void line(const Vec3& p, const Vec3& q) {
    if ((q - p).length() > kTol) out.push_back({Stroke::Line, p, q, {}, 0, {}});
  }
  void path(const std::vector<Vec3>& p) {
    for (std::size_t i = 1; i < p.size(); ++i) line(p[i - 1], p[i]);
  }
  void arc(const Vec3& centre, const Vec3& from, double sweepDeg) {
    if (sweepDeg < 1e-4 || from.length() < kTol) return;
    out.push_back({Stroke::Arc, centre + from, centre + turned(from, n, sweepDeg), centre, sweepDeg, {}});
  }
  void vertex(const Vec3& p) { out.push_back({Stroke::Point, p, p, {}, 0, {}}); }
  double arrow(const std::string& name, const Vec3& tip, const Vec3& dir, double sz) {
    std::vector<std::vector<Vec3>> fills, lines;
    double back = annotation::arrow(name, tip, dir, n, sz, fills, lines);
    for (auto& f : fills) a.fills.push_back({std::move(f), false, {}});
    for (auto& l : lines) path(l);
    return back;
  }

  // ---- text
  double width(const std::string& s, int look = 0) const { return annotation::textWidth(a, s, look) * h; }
  Line one(const std::string& s) const { return {s, "", "", width(s)}; }
  void finish(Block& bl) const {
    bl.w = 0;
    for (auto& l : bl.lines) bl.w = std::max(bl.w, l.w);
    bl.h = bl.lines.empty() ? 0 : h * (1 + spacing * double(bl.lines.size() - 1));
  }
  Line laid(const std::vector<annotation::Bit>& all) const {
    Line l;
    std::vector<annotation::Bit> bits;
    for (auto& b : all)
      if (!bits.empty() && b.lower.empty() && bits.back().lower.empty() && b.look == bits.back().look) bits.back().text += b.text;
      else bits.push_back(b);
    l.main = annotation::words(bits);
    const double small = h * number(a, "FractionHeight");
    for (auto& b : bits) {
      if (b.lower.empty()) {
        const double w = width(b.text, b.look);
        if (b.look & 4) {
          if (!l.bars.empty() && l.bars.back()[2] < 0 && std::abs(l.bars.back()[1] - l.w) < 1e-9) l.bars.back()[1] = l.w + w;
          else l.bars.push_back({l.w, l.w + w, -0.18 * h});
        }
        l.spans.push_back({b.text, b.look & 3, l.w, 0, h});
        l.w += w;
        continue;
      }
      const double up = width(b.text, b.look) * small / h, down = width(b.lower, b.look) * small / h, w = std::max(up, down), x = l.w + 0.12 * h;
      l.spans.push_back({b.text, b.look & 3, x + (w - up) / 2, 0.5 * h + 0.14 * h, small});
      l.spans.push_back({b.lower, b.look & 3, x + (w - down) / 2, 0.5 * h - 0.14 * h - small, small});
      l.bars.push_back({x, x + w, 0.5 * h});
      l.w += w + 0.24 * h;
    }
    return l;
  }
  // Words that do not all look the same, wrapped at spaces.
  Block rich(const std::string& text) const {
    using annotation::Bit;
    Block bl;
    const double wrap = number(a, "WrapWidth") * k;
    int look = annotation::on(a, "Underline") ? 4 : 0;
    for (std::size_t p = 0;;) {
      const auto e = text.find('\n', p);
      std::vector<Bit> cur, word;
      auto end = [&] {                                   // a word is over
        std::vector<Bit> with = cur;
        with.insert(with.end(), word.begin(), word.end());
        if (wrap > 0 && !cur.empty() && laid(with).w > wrap) {
          if (!cur.back().text.empty() && cur.back().lower.empty() && cur.back().text.back() == ' ') cur.back().text.pop_back();
          bl.lines.push_back(laid(cur)), cur = word;
        } else {
          cur = with;
        }
        word.clear();
      };
      std::string l = text.substr(p, e == std::string::npos ? e : e - p);
      if (!l.empty() && l.back() == '\r') l.pop_back();
      for (auto& b : annotation::bits(l, look)) {
        if (!b.lower.empty() || wrap <= 0) {
          word.push_back(b);
          continue;
        }
        for (std::size_t q = 0; q < b.text.size();) {
          const auto s = b.text.find(' ', q);
          word.push_back({b.text.substr(q, s == std::string::npos ? s : s - q + 1), "", b.look});
          if (s == std::string::npos) break;
          end(), q = s + 1;
        }
      }
      end();
      bl.lines.push_back(laid(cur));
      if (e == std::string::npos) break;
      p = e + 1;
    }
    finish(bl);
    return bl;
  }
  Block plain(const std::string& text) const {
    if (annotation::on(a, "Underline") || annotation::hasMarkup(text)) return rich(text);
    Block bl;
    const double wrap = number(a, "WrapWidth") * k;
    std::size_t p = 0;
    while (true) {
      auto e = text.find('\n', p);
      std::string l = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
      if (!l.empty() && l.back() == '\r') l.pop_back();
      if (wrap <= 0 || width(l) <= wrap) {
        bl.lines.push_back(one(l));
      } else {
        std::string cur;
        std::size_t q = 0;
        while (q <= l.size()) {
          auto s = l.find(' ', q);
          std::string word = l.substr(q, s == std::string::npos ? std::string::npos : s - q);
          if (!cur.empty() && width(cur + " " + word) > wrap) bl.lines.push_back(one(cur)), cur = word;
          else cur += (cur.empty() ? "" : " ") + word;
          if (s == std::string::npos) break;
          q = s + 1;
        }
        bl.lines.push_back(one(cur));
      }
      if (e == std::string::npos) break;
      p = e + 1;
    }
    finish(bl);
    return bl;
  }
  // u, v: where in the block `at` is: -1 left/bottom, 0 middle, 1 right/top.
  void place(const Block& bl, const Vec3& at, int u, int v, const Vec3& dir) {
    const Vec3 x = dir.normalized(), y = n.cross(x).normalized();
    double top = v > 0 ? 0 : v == 0 ? bl.h / 2 : bl.h;
    const double small = h * number(a, "ToleranceHeight");
    for (std::size_t i = 0; i < bl.lines.size(); ++i) {
      auto& l = bl.lines[i];
      Vec3 base = at + y * (top - h * (1 + spacing * double(i)));
      if (l.main.empty() && l.upper.empty()) continue;
      if (!l.spans.empty()) {
        const Vec3 from = base - x * (u < 0 ? 0 : u == 0 ? l.w / 2 : l.w);
        double mw = 0;
        for (auto& s : l.spans) {
          a.runs.push_back({s.text, from + x * s.x + y * s.y, x, s.h, -1, s.look});
          mw = std::max(mw, s.x + annotation::textWidth(a, s.text, s.look) * s.h);
        }
        for (auto& b : l.bars) line(from + x * b[0] + y * b[2], from + x * b[1] + y * b[2]);
        if (!l.upper.empty()) a.runs.push_back({l.upper, from + x * (mw + 0.2 * h) + y * (0.5 * h + 0.12 * h), x, small, -1});
        if (!l.lower.empty()) a.runs.push_back({l.lower, from + x * (mw + 0.2 * h) + y * (0.5 * h - 0.12 * h - small), x, small, -1});
        continue;
      }
      if (l.upper.empty() && l.lower.empty()) {
        a.runs.push_back({l.main, base, x, h, u});
        continue;
      }
      Vec3 start = base - x * (u < 0 ? 0 : u == 0 ? l.w / 2 : l.w);
      double mw = width(l.main);
      if (!l.main.empty()) a.runs.push_back({l.main, start, x, h, -1});
      a.runs.push_back({l.upper, start + x * (mw + 0.2 * h) + y * (0.5 * h + 0.12 * h), x, small, -1});
      a.runs.push_back({l.lower, start + x * (mw + 0.2 * h) + y * (0.5 * h - 0.12 * h - small), x, small, -1});
    }
  }
  // Masks and frames go round everything written so far.
  void mask() {
    const std::string m = value(a, "Mask"), f = value(a, "MaskFrame");
    if ((m == "None" && f == "None") || a.runs.empty()) return;
    auto q = annotation::textBox(a);
    const double e = size("MaskMargin");
    Vec3 x = a.runs[0].dir.normalized() * e, y = n.cross(a.runs[0].dir).normalized() * e;
    std::vector<Vec3> box{q[0] - x - y, q[1] + x - y, q[2] + x + y, q[3] - x + y};
    if (f == "Capsule") {
      Vec3 l = (box[0] + box[3]) * 0.5, r = (box[1] + box[2]) * 0.5, up = box[3] - l;
      std::vector<Vec3> loop{box[0], box[1]};
      for (int i = 1; i < 16; ++i) loop.push_back(r + turned(-up, n, i * 180.0 / 16));
      loop.push_back(box[2]), loop.push_back(box[3]);
      for (int i = 1; i < 16; ++i) loop.push_back(l + turned(up, n, i * 180.0 / 16));
      line(box[0], box[1]), line(box[2], box[3]);
      arc(r, -up, 180), arc(l, up, 180);
      box = loop;
    } else if (f == "Rectangle") {
      path({box[0], box[1], box[2], box[3], box[0]});
    }
    if (m != "None") {
      AnnotationFill fill{box, true, {}};
      if (m == "Colour") fill.color = Color::fromHex(value(a, "MaskColour"));
      a.fills.insert(a.fills.begin(), fill);
    }
  }
};

// What the dimension says, as written lines. `below`: the second units when they go under the line.
Block figures(Sketch& s, Block* below) {
  Annotation& a = s.a;
  const double v = measure(a);
  const bool length = a.kind == "Linear" || a.kind == "Aligned" || a.kind == "Rotated" || a.kind == "Radius" || a.kind == "Diameter" ||
                      a.kind == "Ordinate" || a.kind == "CurveLength" || a.kind == "ArcLength" || a.kind == "Jogged";
  auto write = [&](double x) { return a.kind == "Angle" ? annotation::formatAngle(a, x) : annotation::formatLength(a, x); };
  auto tolerance = [&](double x) {  // tolerances have places of their own
    Annotation t = a;
    t.overrides["Precision"] = t.overrides["AnglePrecision"] = value(a, "TolerancePrecision");
    t.overrides["ShowUnits"] = "No", t.overrides["RoundTo"] = "0", t.overrides["LengthFactor"] = "1";
    return a.kind == "Angle" ? annotation::formatAngle(t, x) : annotation::formatLength(t, x);
  };
  const std::string tol = length || a.kind == "Angle" ? value(a, "Tolerance") : "None";
  // Tolerances are given in the dimension's own unit.
  Annotation unit = a;
  double per = 1;
  if (a.kind != "Angle") {
    std::string u = value(a, "LengthUnits");
    if (u == "ModelUnits") u = value(a, "DocumentUnits");
    per = u == "Centimetres" ? 10 : u == "Metres" ? 1000 : u == "Inches" ? 25.4 : u == "Feet" ? 304.8 : 1;
    per /= a.styled.count("OnPage") && a.measureScale == 1 ? 1 : annotation::modelMm(a);  // in the file's unit
  }
  const double up = number(a, "ToleranceUpper"), lo = number(a, "ToleranceLower");

  std::string measured = formatMeasure(a, v), upper, lower;
  if (tol == "Symmetrical") measured += " \xC2\xB1" + tolerance(up * per);
  if (tol == "Deviation") upper = "+" + tolerance(up * per), lower = "-" + tolerance(lo * per);
  if (tol == "Limits") {
    double f = a.kind == "Angle" ? 1 : number(a, "LengthFactor");
    upper = tolerance(v * f + up * per), lower = tolerance(v * f - lo * per);
    measured = formatMeasure(a, 0);
    measured = a.kind == "Radius" || a.kind == "Jogged" ? "R" : a.kind == "ArcLength" ? "\xE2\x8C\x92" : a.kind == "Diameter" ? "\xC3\x98" : "";
  }
  if (on(a, "StackFractions") && length) measured = annotation::stacked(measured);
  if (isDimension(a) && a.kind != "CentreMark") measured = value(a, "Prefix") + measured + value(a, "Suffix");
  if (length && on(a, "Alternate")) {
    std::string second = annotation::formatLength(a, v, true);
    if (tol != "None") {                                 // the same tolerance, in the second unit
      Annotation t = a;
      t.overrides["AltRoundTo"] = "0", t.overrides["LengthFactor"] = "1", t.overrides["ShowUnits"] = "No";
      auto also = [&](double x) { return annotation::formatLength(t, x, true); };
      const double f = number(a, "LengthFactor");
      if (tol == "Symmetrical") second += " \xC2\xB1" + also(up * per);
      else if (tol == "Deviation") second += " +" + also(up * per) + "/-" + also(lo * per);
      else second = also(v * f + up * per) + "/" + also(v * f - lo * per);
    }
    if (on(a, "StackFractions") && tol != "Limits" && tol != "Deviation") second = annotation::stacked(second);
    std::string alt = value(a, "AltPrefix") + second + value(a, "AltSuffix");
    if (below && on(a, "AltBelow")) *below = s.plain(alt);
    else measured += alt;
  }
  std::string text = a.text;
  const bool figure = text.find("<>") != std::string::npos;
  for (std::size_t p = 0; (p = text.find("<>", p)) != std::string::npos; p += measured.size()) text.replace(p, 2, measured);
  for (auto& [f, now] : a.fields)
    for (std::size_t p = 0; (p = text.find("%<" + f + ">%", p)) != std::string::npos; p += now.size()) text.replace(p, f.size() + 4, now);
  Block bl = s.plain(text);
  if (figure && !upper.empty() && !bl.lines.empty()) {
    auto& l = bl.lines.back();
    l.upper = upper, l.lower = lower;
    l.w += 0.2 * s.h + std::max(s.width(upper), s.width(lower)) * number(a, "ToleranceHeight");
    s.finish(bl);
  }
  a.display.clear();
  for (auto& l : bl.lines) a.display += (a.display.empty() ? "" : "\n") + l.main + (l.upper.empty() ? "" : " " + l.upper + "/" + l.lower);
  if (below)
    for (auto& l : below->lines) a.display += "\n" + l.main;
  return bl;
}

// Straight dimensions: the line from q1 to q2 with arrows, text and what fits where.
void dimensionLine(Sketch& s, const Vec3& q1, const Vec3& q2) {
  Annotation& a = s.a;
  Vec3 e = q2 - q1;
  const double len = e.length();
  if (len < kTol) throw GeometryError("the dimension has no length");
  e = e / len;
  Block below, bl = figures(s, &below);
  const Vec3 dir = value(a, "TextAngle") == "Horizontal" ? s.pl.xAxis : readable(s.pl, e);
  const Vec3 tup = s.n.cross(dir).normalized();
  const std::string place = value(a, "TextPlace"), a1 = value(a, "Arrow1"), a2 = value(a, "Arrow2");
  const double asz = s.size("ArrowSize");
  auto reach = [&](const Block& x) { return std::abs(dir.dot(e)) * x.w + std::abs(tup.dot(e)) * x.h; };
  const double along = std::max(reach(bl), reach(below));
  const double heads = (a1 == "None" || a1 == "Tick" || a1 == "Dot" ? 0 : asz) + (a2 == "None" || a2 == "Tick" || a2 == "Dot" ? 0 : asz);
  const std::string fitA = value(a, "ArrowFit"), fitT = value(a, "TextFit");
  const bool inLine = place == "InLine";
  bool in = fitA == "Inside" || (fitA == "Auto" && len >= heads * 1.2);
  bool textIn = fitT == "Inside" || (fitT == "Auto" && along + (inLine ? 2 * s.gap : 0) <= len - (in ? heads : 0));
  if (inLine && textIn && fitA == "Auto" && len < heads + along + 2 * s.gap) in = false;

  // From where to where the line runs, measured from q1.
  double from = 0, to = len;
  const double beyond = s.size("LineBeyond"), tail = 2 * asz;
  from -= beyond, to += beyond;
  if (!in) from = std::min(from, -tail), to = std::max(to, len + tail);
  double t = len / 2;
  Vec3 at;
  // The side the text goes to: up as it is read.
  Vec3 side = s.n.cross(e).normalized();
  if (side.dot(tup) < -1e-6 || (std::abs(side.dot(tup)) <= 1e-6 && side.dot(s.pl.xAxis) > 0)) side = -side;
  auto off = [&](const Block& x) { return side * ((std::abs(tup.dot(side)) * x.h + std::abs(dir.dot(side)) * x.w) / 2 + s.gap); };
  if (a.textAt) {
    at = project(s.pl, *a.textAt);
    t = (at - q1).dot(e);
    from = std::min(from, t - along / 2), to = std::max(to, t + along / 2);
  } else {
    if (!textIn) {
      bool atEnd = e.dot(dir) >= -1e-9;           // right as it is read
      if (fitT == "Left") atEnd = !atEnd;
      double start = atEnd ? to : from;
      if (in) start += atEnd ? 0.3 * asz : -0.3 * asz;
      t = start + (atEnd ? along / 2 : -along / 2) + (inLine ? (atEnd ? s.gap : -s.gap) : 0);
      if (inLine) from = std::min(from, start), to = std::max(to, start);
      else from = std::min(from, t - along / 2), to = std::max(to, t + along / 2);
    }
    at = q1 + e * t;
    if (!inLine) at += place == "Below" ? -off(bl) : off(bl);
  }
  s.place(bl, at, 0, 0, dir);
  if (!below.lines.empty()) {
    Vec3 on = q1 + e * t;
    s.place(below, on + (inLine ? off(bl) * -1.0 + off(below) * -1.0 : place == "Below" ? off(below) : -off(below)), 0, 0, dir);
  }
  // Arrows, and the line up to the back of them.
  double s1 = 0, s2 = 0;
  if (in) {
    s1 = s.arrow(a1, q1, -e, asz), s2 = s.arrow(a2, q2, e, asz);
  } else {
    s1 = s.arrow(a1, q1, e, asz), s2 = s.arrow(a2, q2, -e, asz);
  }
  auto draw = [&](double x0, double x1) {
    // Leave a hole for text on the line.
    const double g0 = t - along / 2 - s.gap, g1 = t + along / 2 + s.gap;
    const bool over = inLine && !(a.textAt && std::abs((at - (q1 + e * t)).length()) > bl.h);
    auto piece = [&](double p0, double p1) {
      if (p1 - p0 > kTol) s.line(q1 + e * p0, q1 + e * p1);
    };
    if (!over || g1 <= x0 || g0 >= x1) return piece(x0, x1);
    piece(x0, std::min(x1, g0));
    piece(std::max(x0, g1), x1);
  };
  if (in) {
    draw(from < -kTol ? from : s1, to > len + kTol ? to : len - s2);
  } else {
    draw(from, -s1);
    if (on(a, "LineBetween")) draw(0, len);
    draw(len + s2, to);
  }
}

void extensionLine(Sketch& s, const Vec3& from, const Vec3& to, const Vec3& dir) {
  double l = (to - from).dot(dir), sg = l > 0 ? 1.0 : -1.0;
  const double gap = s.size("ExtensionOffset"), beyond = s.size("ExtensionBeyond"), fixed = s.size("ExtensionLength");
  l = std::abs(l);
  double start = fixed > 0 ? std::max(gap, l - fixed) : gap;
  if (l + beyond > start && l > gap * 0.5) s.line(from + dir * (sg * start), to + dir * (sg * beyond));
}

// Text beside or above the end of a leader. `at`: the end; `from`: where the line comes from.
void leaderText(Sketch& s, const Block& bl, const Vec3& at, const Vec3& from, bool horizontal, bool above, bool landing, double landingLength, const std::string& place = "Middle") {
  if (bl.lines.empty() || (bl.lines.size() == 1 && bl.lines[0].main.empty() && bl.lines[0].upper.empty())) return;
  Vec3 out = at - from;
  Vec3 dir = horizontal ? s.pl.xAxis : readable(s.pl, out.length() > kTol ? out : s.pl.xAxis);
  double sg = out.dot(dir) >= -1e-9 ? 1.0 : -1.0;
  double ll = landing && horizontal ? landingLength : 0;
  if (s.a.textAt) return s.place(bl, project(s.pl, *s.a.textAt), 0, 0, dir);
  if (above) {
    double w = std::max(ll, bl.w + 2 * s.gap);
    Vec3 up = s.n.cross(dir).normalized();
    s.line(at, at + dir * (sg * w));
    s.place(bl, at + dir * (sg * w / 2) + up * s.gap, 0, -1, dir);
    return;
  }
  Vec3 end = at + dir * (sg * ll);
  s.line(at, end);
  const Vec3 up = s.n.cross(dir).normalized() * (s.h / 2);
  if (place == "FirstLine" || place == "Top") s.place(bl, end + dir * (sg * s.gap) + (place == "Top" ? Vec3{} : up), sg > 0 ? -1 : 1, 1, dir);
  else if (place == "LastLine") s.place(bl, end + dir * (sg * s.gap) - up, sg > 0 ? -1 : 1, -1, dir);
  else s.place(bl, end + dir * (sg * s.gap), sg > 0 ? -1 : 1, 0, dir);
}

void centreMark(Sketch& s, const Vec3& c, double r) {
  const std::string how = value(s.a, "CentreMark");
  const bool lines = how == "MarkAndLines";
  if (how == "None" && s.a.kind != "CentreMark") return;
  const double m = s.size("CentreMarkSize");
  for (Vec3 d : {s.pl.xAxis, s.pl.yAxis}) {
    s.line(c - d * m, c + d * m);
    if (lines && r > 2 * m) s.line(c + d * (2 * m), c + d * (r + m)), s.line(c - d * (2 * m), c - d * (r + m));
  }
}

}  // namespace

int pieces(const TopoDS_Shape& curve) {
  int n = 0;
  for (TopExp_Explorer e(curve, TopAbs_EDGE); e.More(); e.Next()) ++n;
  return n;
}
bool isDimension(const Annotation& a) { return a.kind != "Text" && a.kind != "Dot" && a.kind != "Leader" && a.kind != "Table"; }

// A linear dimension runs level when its line is placed over or under the points, upright when
// beside them; between two points on a level or upright line there is only one way.
Vec3 linearAxis(const Plane& pl, const Vec3& p, const Vec3& q, const Vec3& at) {
  auto uv = [&](const Vec3& v) { return std::pair{(v - p).dot(pl.xAxis), (v - p).dot(pl.yAxis)}; };
  auto [u, v] = uv(q);
  auto [x, y] = uv(at);
  const double eps = 1e-6 * (std::abs(u) + std::abs(v));
  if (std::abs(u) <= eps) return pl.yAxis;
  if (std::abs(v) <= eps) return pl.xAxis;
  const bool besideX = x < std::min(0.0, u) || x > std::max(0.0, u), besideY = y < std::min(0.0, v) || y > std::max(0.0, v);
  if (besideX != besideY) return besideY ? pl.xAxis : pl.yAxis;
  return std::abs(y - v / 2) >= std::abs(x - u / 2) ? pl.xAxis : pl.yAxis;
}

double measure(const Annotation& a) {
  const auto& p = a.points;
  const Plane& pl = a.plane;
  if ((a.kind == "Linear" || a.kind == "Aligned") && p.size() >= 3) {
    Vec3 d = inPlane(pl, p[1] - p[0]);
    if (a.kind == "Aligned") return d.length() * a.measureScale;
    return std::abs(d.dot(linearAxis(pl, p[0], p[1], p[2]))) * a.measureScale;
  }
  if ((a.kind == "Rotated" || a.kind == "Ordinate") && p.size() >= 4) {
    Vec3 d = inPlane(pl, p[3] - p[0]).normalized();
    double v = (p[1] - p[0]).dot(d) * a.measureScale;
    return a.kind == "Rotated" ? std::abs(v) : v;
  }
  if (a.kind == "ArcLength" && p.size() >= 4) {
    const Vec3 d1 = inPlane(pl, p[1] - p[0]), d2 = inPlane(pl, p[2] - p[0]);
    return d1.length() * ccw(d1, d2, pl.normal()) * kPi / 180 * a.measureScale;
  }
  if ((a.kind == "Radius" || a.kind == "Diameter" || a.kind == "Jogged") && p.size() >= 2) {
    double r = inPlane(pl, p[1] - p[0]).length();
    return (a.kind == "Diameter" ? 2 * r : r) * a.measureScale;
  }
  if (a.kind == "Angle" && p.size() >= 4) {
    Vec3 n = pl.normal(), d1 = inPlane(pl, p[1] - p[0]), d2 = inPlane(pl, p[2] - p[0]), l = inPlane(pl, p[3] - p[0]);
    double t = ccw(d1, d2, n), s = ccw(d1, l, n);
    return s <= t ? t : 360 - t;
  }
  if (a.kind == "Area" || a.kind == "Volume" || a.kind == "CurveLength") return a.value;
  return 0.0;
}

std::string formatMeasure(const Annotation& a, double v) {
  if (a.styled.count("Missing")) return "####";   // what it measured is gone
  if (a.kind == "ArcLength") return "\xE2\x8C\x92" + annotation::formatLength(a, v);  // ⌒
  if (a.kind == "Radius" || a.kind == "Jogged") return "R" + annotation::formatLength(a, v);
  if (a.kind == "Diameter") return "\xC3\x98" + annotation::formatLength(a, v);  // Ø
  if (a.kind == "Angle") return annotation::formatAngle(a, v);
  if (a.kind == "Area") return annotation::formatArea(a, v);
  if (a.kind == "Volume") return annotation::formatVolume(a, v);
  if (isDimension(a) && a.kind != "CentreMark") return annotation::formatLength(a, v);
  return "";
}

TopoDS_Shape build(Annotation& a) {
  const auto strokes = draw(a);
  const Vec3 n = a.plane.normal();
  BRep_Builder b;
  TopoDS_Compound c;
  b.MakeCompound(c);
  for (auto& s : strokes) {
    if (s.kind == Stroke::Line) b.Add(c, BRepBuilderAPI_MakeEdge(occ::P(s.a), occ::P(s.b)).Edge());
    if (s.kind == Stroke::Curve) {
      Handle(TColgp_HArray1OfPnt) pts = new TColgp_HArray1OfPnt(1, int(s.through.size()));
      for (std::size_t i = 0; i < s.through.size(); ++i) pts->SetValue(int(i) + 1, occ::P(s.through[i]));
      GeomAPI_Interpolate ip(pts, false, 1e-6);
      ip.Perform();
      if (ip.IsDone()) b.Add(c, BRepBuilderAPI_MakeEdge(ip.Curve()).Edge());
    }
    if (s.kind == Stroke::Point) b.Add(c, BRepBuilderAPI_MakeVertex(occ::P(s.a)).Vertex());
    if (s.kind == Stroke::Arc) {
      GC_MakeArcOfCircle mk(occ::P(s.a), occ::P(s.centre + turned(s.a - s.centre, n, s.sweep / 2)), occ::P(s.b));
      if (mk.IsDone()) b.Add(c, BRepBuilderAPI_MakeEdge(mk.Value()).Edge());
    }
  }
  return c;
}

std::vector<Stroke> draw(Annotation& a) {
  Sketch s(a);
  Plane& pl = s.pl;
  const Vec3 n = s.n;
  std::vector<Vec3> p;
  for (const auto& q : a.points) p.push_back(project(pl, q));
  auto need = [&](std::size_t k) {
    if (p.size() < k) throw GeometryError(a.kind + " needs " + std::to_string(k) + " points");
  };
  const bool measuredText = a.kind == "Area" || a.kind == "Volume" || a.kind == "CurveLength";

  if (a.kind == "Text" || (measuredText && p.size() == 1)) {
    need(1);
    auto bl = figures(s, nullptr);
    const std::string ha = value(a, "HorizontalAlign"), va = value(a, "VerticalAlign");
    s.place(bl, p[0], ha == "Left" ? -1 : ha == "Right" ? 1 : 0, va == "Bottom" ? -1 : va == "Top" ? 1 : 0, pl.xAxis);
    if (a.runs.empty()) s.vertex(p[0]);
  } else if (a.kind == "Dot") {
    need(1);
    figures(s, nullptr);
    s.vertex(p[0]);
  } else if (a.kind == "Table") {
    need(1);
    std::vector<std::vector<std::string>> rows;
    std::string text = a.text;
    for (auto& [f, now] : a.fields)
      for (std::size_t q = 0; (q = text.find("%<" + f + ">%", q)) != std::string::npos; q += now.size()) text.replace(q, f.size() + 4, now);
    a.display = text;
    std::size_t cols = 0;
    for (std::size_t q = 0; q <= text.size();) {
      auto e = std::min(text.find('\n', q), text.size());
      std::vector<std::string> row;
      for (std::size_t c = q; c <= e;) {
        auto t = std::min(text.find('\t', c), e);
        row.push_back(text.substr(c, t - c));
        c = t + 1;
      }
      cols = std::max(cols, row.size());
      rows.push_back(row);
      q = e + 1;
    }
    const double pad = 0.8 * s.h, rh = 2 * s.h;
    std::vector<double> x{0};
    for (std::size_t c = 0; c < cols; ++c) {
      double w = 3 * s.h;
      for (auto& r : rows)
        if (c < r.size()) w = std::max(w, s.width(r[c]) + 2 * pad);
      x.push_back(x.back() + w);
    }
    auto at = [&](double u, double v) { return p[0] + pl.xAxis * u - pl.yAxis * v; };
    const double H = rh * double(rows.size());
    for (std::size_t r = 0; r <= rows.size(); ++r) s.line(at(0, rh * double(r)), at(x.back(), rh * double(r)));
    for (double u : x) s.line(at(u, 0), at(u, H));
    for (std::size_t r = 0; r < rows.size(); ++r)
      for (std::size_t c = 0; c < rows[r].size(); ++c) {
        const std::string& t = rows[r][c];
        if (t.empty()) continue;
        // Figures line up on the right, words on the left.
        bool fig = r > 0 && t.find_first_not_of("0123456789.,-+ ") == std::string::npos;
        s.place(s.plain(t), at(fig ? x[c + 1] - pad : x[c] + pad, rh * double(r) + rh / 2), fig ? 1 : -1, 0, pl.xAxis);
      }
  } else if (a.kind == "Linear" || a.kind == "Aligned" || a.kind == "Rotated") {
    need(a.kind == "Rotated" ? 4 : 3);
    Vec3 dirA;
    if (a.kind == "Rotated") {
      dirA = inPlane(pl, p[3] - p[0]).normalized();
      if (dirA.length() < 0.5) throw GeometryError("the dimension has no direction");
    } else if (a.kind == "Aligned") {
      dirA = inPlane(pl, p[1] - p[0]).normalized();
      if (dirA.length() < 0.5) throw GeometryError("the two points are the same");
    } else {
      dirA = linearAxis(pl, p[0], p[1], p[2]);
    }
    Vec3 dirB = n.cross(dirA).normalized();
    double lineAt = (p[2] - p[0]).dot(dirB);
    Vec3 q1 = p[0] + dirB * lineAt;
    Vec3 q2 = p[1] + dirB * ((p[0] - p[1]).dot(dirB) + lineAt);
    if (on(a, "ExtensionLine1")) extensionLine(s, p[0], q1, dirB);
    if (on(a, "ExtensionLine2")) extensionLine(s, p[1], q2, dirB);
    dimensionLine(s, q1, q2);
  } else if (a.kind == "Radius" || a.kind == "Diameter") {
    need(3);
    const Vec3 c = p[0], tip = p[1];
    const double r = (tip - c).length(), asz = s.size("ArrowSize");
    if (r < kTol) throw GeometryError("the circle has no size");
    const Vec3 d = (tip - c) / r;
    const bool outside = (p[2] - c).length() > r;
    Vec3 out = (p[2] - tip).length() > kTol ? (p[2] - tip).normalized() : d;
    const std::string head = value(a, "Arrow1");
    Block below, bl = figures(s, &below);
    if (!below.lines.empty()) {
      for (auto& l : below.lines) bl.lines.push_back(l);
      s.finish(bl);
    }
    double back = s.arrow(head, tip, a.kind == "Diameter" && outside ? d : -out, asz);
    if (a.kind == "Diameter") {
      Vec3 other = c - d * r;
      double b2 = s.arrow(head, other, -d, asz);
      if (outside) s.line(other + d * b2, tip - d * back), s.line(tip, p[2]);
      else s.line(other + d * b2, tip - d * back);
    } else {
      s.line(tip + out * back, p[2]);
    }
    const bool horizontal = value(a, "RadialTextAngle") == "Horizontal", above = value(a, "RadialTextPlace") != "InLine";
    if (a.kind == "Diameter" && !outside && !a.textAt) {  // on the line through the circle
      Vec3 dir = readable(pl, d), up = n.cross(dir).normalized();
      Vec3 at = c + d * (p[2] - c).dot(d);
      s.place(bl, at + up * s.gap, 0, -1, dir);
    } else {
      leaderText(s, bl, p[2], tip, horizontal, above, true, s.size("LandingLength"));
    }
    centreMark(s, c, r);
  } else if (a.kind == "Angle" || a.kind == "ArcLength") {
    need(4);
    const bool turn360 = a.kind == "ArcLength";      // from the start to the end of the arc, never the other way round
    const Vec3 v = p[0];
    Vec3 d1 = (p[1] - v).normalized(), d2 = (p[2] - v).normalized();
    if (d1.length() < 0.5 || d2.length() < 0.5) throw GeometryError("the angle legs need length");
    double l1 = (p[1] - v).length(), l2 = (p[2] - v).length();
    const double R = (p[3] - v).length();
    if (R < kTol) throw GeometryError("pick the arc location away from the vertex");
    if (!turn360 && ccw(d1, p[3] - v, n) > ccw(d1, d2, n)) std::swap(d1, d2), std::swap(l1, l2);
    const double sweep = ccw(d1, d2, n), arcLen = R * sweep * kPi / 180;
    if (sweep < 1e-6) throw GeometryError("the two directions are the same");
    for (auto [key, d, l] : {std::tuple{"ExtensionLine1", d1, l1}, std::tuple{"ExtensionLine2", d2, l2}}) {
      if (!on(a, key)) continue;
      if (turn360) extensionLine(s, v + d * l, v + d * R, d);
      else if (R > l + s.size("ExtensionOffset")) s.line(v + d * (l + s.size("ExtensionOffset")), v + d * (R + s.size("ExtensionBeyond")));
    }
    Block bl = figures(s, nullptr);
    const double asz = s.size("ArrowSize"), deg = 180 / kPi / R;     // degrees for one mm of arc
    const std::string place = value(a, "TextPlace"), a1 = value(a, "Arrow1"), a2 = value(a, "Arrow2"), fitA = value(a, "ArrowFit");
    const bool in = fitA == "Inside" || (fitA == "Auto" && arcLen >= 2.4 * asz);
    double mid = sweep / 2;
    Vec3 at;
    if (a.textAt) {
      at = project(pl, *a.textAt);
      mid = ccw(d1, at - v, n);
    }
    Vec3 radial = turned(d1, n, mid);
    Vec3 dir = value(a, "TextAngle") == "Horizontal" ? pl.xAxis : readable(pl, n.cross(radial)), up = n.cross(dir).normalized();
    const double across = (std::abs(up.dot(radial)) * bl.h + std::abs(dir.dot(radial)) * bl.w) / 2, along = std::abs(up.dot(radial)) * bl.w + std::abs(dir.dot(radial)) * bl.h;
    const bool inLine = place == "InLine" && along + 2 * s.gap < arcLen - (in ? 2 * asz : 0);
    if (!a.textAt) at = v + radial * (R + (inLine ? 0 : place == "Below" ? -(across + s.gap) : across + s.gap));
    s.place(bl, at, 0, 0, dir);
    // Arrowheads are turned to lie on the arc.
    const double turn = std::min(asz * deg, 80.0) / 2;
    auto tangent = [&](double t, double toward) { return n.cross(turned(d1, n, t)) * toward; };
    double b1 = s.arrow(a1, v + d1 * R, in ? tangent(turn, -1) : tangent(-turn, 1), asz);
    double b2 = s.arrow(a2, v + d2 * R, in ? tangent(sweep - turn, 1) : tangent(sweep + turn, -1), asz);
    auto span = [&](double t0, double t1) {
      if (t1 > t0) s.arc(v, turned(d1, n, t0) * R, std::min(t1 - t0, 359.99));
    };
    if (in) {
      double t0 = b1 * deg, t1 = sweep - b2 * deg;
      if (inLine && !a.textAt) span(t0, mid - (along / 2 + s.gap) * deg), span(mid + (along / 2 + s.gap) * deg, t1);
      else span(t0, t1);
    } else {
      span(-2 * asz * deg, -b1 * deg), span(0, sweep), span(sweep + b2 * deg, sweep + 2 * asz * deg);
    }
  } else if (a.kind == "Jogged") {
    // The radius of a curve whose centre is too far away to show: from the curve along the radius,
    // across at the jog, then on to a centre shown in its place.
    need(5);
    const Vec3 c = p[0];
    const double r = (p[1] - c).length(), asz = s.size("ArrowSize");
    if (r < kTol) throw GeometryError("the circle has no size");
    Vec3 u = (p[2] - c).normalized();
    if (u.length() < 0.5) u = (p[1] - c) / r;
    const Vec3 w = n.cross(u), rim = c + u * r;
    const bool outside = (p[2] - c).length() > r;
    const double side = (p[3] - c).dot(w), half = std::max(std::abs(side) / 2, asz / 2), from = std::min((p[3] - c).dot(u), r);
    const double lo = from + half, hi = std::max(lo, std::max((p[3] - c).dot(u), r) - half - asz), jog = std::clamp((p[4] - c).dot(u), lo, hi);
    const Vec3 j1 = c + u * (jog + half), j2 = c + u * (jog - half) + w * side;
    const double back = s.arrow(value(a, "Arrow1"), rim, u, asz);
    s.line(rim - u * back, j1);
    if (std::abs(side) < asz) {
      const Vec3 m = (j1 + j2) * 0.5, z = w * (asz / 2);
      s.path({j1, m + u * (half / 2) + z, m - u * (half / 2) - z, j2});
    } else {
      s.line(j1, j2);
    }
    s.line(j2, p[3]);
    if (outside) s.line(rim, p[2]);
    Block bl = figures(s, nullptr);
    const Vec3 dir = value(a, "TextAngle") == "Horizontal" ? pl.xAxis : readable(pl, u);
    if (a.textAt) s.place(bl, project(pl, *a.textAt), 0, 0, dir);
    else s.place(bl, p[2] + n.cross(dir).normalized() * s.gap, 0, -1, dir);
  } else if (a.kind == "Ordinate") {
    need(4);
    Vec3 ax = inPlane(pl, p[3] - p[0]).normalized(), run = n.cross(ax).normalized();
    Vec3 off = p[2] - p[1];
    if (off.dot(run) < 0) run = -run;
    const double L = off.dot(run), side = off.dot(ax), k1 = s.size("Kink1"), k2 = s.size("Kink2");
    std::vector<Vec3> path{p[1] + run * std::min(L, s.size("ExtensionOffset"))};
    if (std::abs(side) > 1e-3 * std::max(1.0, L)) {
      double bend = std::max(L - k1 - k2, path.size() ? s.size("ExtensionOffset") : 0.0), end = std::max(bend, L - k1);
      path.push_back(p[1] + run * bend);
      path.push_back(p[1] + run * end + ax * side);
    }
    path.push_back(p[2]);
    s.path(path);
    Block bl = figures(s, nullptr);
    Vec3 dir = readable(pl, run);
    if (a.textAt) s.place(bl, project(pl, *a.textAt), 0, 0, dir);
    else s.place(bl, p[2] + run * s.gap, dir.dot(run) > 0 ? -1 : 1, 0, dir);
  } else if (a.kind == "CentreMark") {
    need(2);
    a.display.clear();
    centreMark(s, p[0], (p[1] - p[0]).length());
  } else if (a.kind == "Leader" || measuredText) {
    need(2);
    std::vector<Vec3> q;
    for (auto& x : p)
      if (q.empty() || (x - q.back()).length() > kTol) q.push_back(x);
    if (q.size() < 2) throw GeometryError("the leader has no length");
    const std::string how = value(a, "LeaderLine");
    if (how != "None") {
      Vec3 d = q[0] - q[1];
      double back = std::min(s.arrow(value(a, "LeaderArrow"), q[0], d, s.size("LeaderArrowSize")), d.length() * 0.95);
      auto l = q;
      l[0] = q[0] - d.normalized() * back;
      if (how == "Curved" && l.size() > 2) {
        s.out.push_back({Stroke::Curve, l.front(), l.back(), {}, 0, l});
      } else {
        s.path(l);
      }
    }
    leaderText(s, figures(s, nullptr), q.back(), q[q.size() - 2], value(a, "LeaderTextAngle") == "Horizontal", value(a, "LeaderTextPlace") == "Above",
               on(a, "Landing") && how != "None", s.size("LandingLength"), value(a, "LeaderTextPlace"));
  } else {
    throw GeometryError("unknown annotation kind " + a.kind);
  }
  s.mask();
  if (!a.runs.empty()) {
    for (auto& q : annotation::textBox(a)) s.vertex(q);  // so the letters count in the object's size
    auto& r = a.runs.front();
    a.textDir = r.dir;
    a.textPoint = r.at - r.dir * (annotation::textWidth(a, r.text, r.look) * r.height * 0.5 * r.align);
  } else {
    a.textDir = pl.xAxis;
    a.textPoint = p.empty() ? pl.origin : p[0];
  }
  return std::move(s.out);
}

TopoDS_Shape mapAnnotation(Annotation& a, const PointMap& f) {
  const Vec3 n0 = a.plane.normal();
  for (auto& q : a.points) q = f(q);
  if (a.textAt) a.textAt = f(*a.textAt);
  Vec3 o = f(a.plane.origin);
  Vec3 x = f(a.plane.origin + a.plane.xAxis) - o, y = f(a.plane.origin + a.plane.yAxis) - o, z = f(a.plane.origin + n0) - o;
  const double sx = x.length(), sy = y.length();
  if (sx < kTol || sy < kTol) return build(a);  // seen edge-on: leave the plane, the points say the rest
  a.plane.origin = o;
  a.plane.xAxis = x / sx;
  Vec3 yy = y - a.plane.xAxis * y.dot(a.plane.xAxis);
  if (yy.length() < kTol) return build(a);
  a.plane.yAxis = yy.normalized();
  // Mirrored: letters stay readable, from the side they were read from.
  if (a.plane.normal().dot(z) < 0) {
    a.plane.xAxis = -a.plane.xAxis;
    if (a.kind == "Text" || a.kind == "Table") {
      auto h = annotation::value(a, "HorizontalAlign");
      if (h != "Center") annotation::override_(a, "HorizontalAlign", h == "Left" ? "Right" : "Left");
    }
  }
  // Text grows with the drawing; the letters of a dimension keep their size.
  const double s = std::sqrt(sx * sy);
  if ((a.kind == "Text" || a.kind == "Table") && std::abs(s - 1) > 1e-9) {
    char b[32];
    std::snprintf(b, sizeof b, "%.9g", number(a, "TextHeight") * s);
    annotation::override_(a, "TextHeight", b);
    if (double w = number(a, "WrapWidth"); w > 0) {
      std::snprintf(b, sizeof b, "%.9g", w * s);
      annotation::override_(a, "WrapWidth", b);
    }
  }
  return build(a);
}

std::vector<std::vector<Vec3>> curveArrows(const Object& o) {
  std::vector<std::vector<Vec3>> fills, lines;
  if (!o.drafting || !o.drafting->arrows || o.shape.IsNull()) return fills;
  Vec3 s0, s1, t0, t1;
  try {
    mdl::curveEnds(o.shape, s0, s1, t0, t1);
  } catch (const std::exception&) {
    return fills;
  }
  auto& a = *o.drafting->arrows;
  // Flat on the plane the curve lies in, or on the ground.
  Plane hint;
  auto pl = planeOf(o.shape, hint);
  Vec3 n = pl ? pl->normal() : Vec3{0, 0, 1};
  auto up = [&](const Vec3& t) { return n.cross(t).length() > 1e-6 ? n : Vec3{0, 1, 0}; };
  if (!a.start.empty()) annotation::arrow(a.start, s0, -t0, up(t0), a.size, fills, lines);
  if (!a.end.empty()) annotation::arrow(a.end, s1, t1, up(t1), a.size, fills, lines);
  return fills;
}

}  // namespace drafting
}  // namespace ak
