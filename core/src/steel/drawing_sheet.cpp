#include "drawing_sheet.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace ak::steel::sheet {
namespace {

constexpr double kPi = 3.14159265358979323846;

std::string whole(double v) {
  char b[32];
  const double r = std::round(v);
  std::snprintf(b, sizeof b, std::fabs(v - r) < 0.05 ? "%.0f" : "%.1f", std::fabs(v - r) < 0.05 ? r : v);
  return b;
}

layouts::Item item(layouts::Item::Kind kind, int layer) {
  layouts::Item i;
  i.kind = kind;
  i.layer = LayerId(layer);
  i.pen.color = {0, 0, 0};
  i.pen.width = layer == kSeen ? 0.35 : layer == kFrame ? 0.5 : layer == kHidden ? 0.18 : 0.18;
  if (layer == kHidden) i.dashes = {1.8, 0.9};
  if (layer == kAxis) i.dashes = {6, 1.2, 1.2, 1.2};
  return i;
}

// Equal steps in a row are written together: 3*70=210.
struct Step {
  double from, to;
  std::string text;
};
std::vector<Step> steps(const std::vector<double>& places, const std::vector<double>& values) {
  std::vector<Step> out;
  std::size_t i = 0;
  while (i < values.size()) {
    std::size_t j = i + 1;
    while (j < values.size() && std::fabs(values[j] - values[i]) < 0.5) ++j;
    const std::size_t n = j - i;
    if (n >= 3) {
      double total = 0;
      for (std::size_t k = i; k < j; ++k) total += values[k];
      out.push_back({places[i], places[j], std::to_string(n) + "*" + whole(values[i]) + "=" + whole(total)});
      i = j;
    } else {
      out.push_back({places[i], places[i + 1], whole(values[i])});
      ++i;
    }
  }
  return out;
}

}  // namespace

const char* layerName(int layer) {
  switch (layer) {
    case kSeen: return "Outline";
    case kHidden: return "Hidden";
    case kDim: return "Dimensions";
    case kText: return "Text";
    case kFrame: return "Frame";
    default: return "Axes";
  }
}

// Widths of the drawing font, in capital heights: close enough to place and fit words.
double textWidth(const std::string& s, double height) {
  double w = 0;
  for (unsigned char c : s) {
    if (std::isupper(c)) w += c == 'I' ? 0.4 : c == 'M' || c == 'W' ? 1.2 : 0.95;
    else if (std::isdigit(c)) w += 0.78;
    else if (std::islower(c)) w += c == 'i' || c == 'l' ? 0.35 : c == 'm' || c == 'w' ? 1.1 : 0.74;
    else w += 0.45;
  }
  return w * height;
}

void Panel::cover(double x, double y) {
  x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
}

void Panel::line(Point a, Point b, int layer) { poly({a, b}, layer); }

void Panel::poly(const std::vector<Point>& pts, int layer, bool closed) {
  layouts::Item i = item(layouts::Item::Stroke, layer);
  i.paths.push_back({});
  for (const Point& p : pts) i.paths[0].push_back({p.x, p.y}), cover(p.x, p.y);
  i.closed = closed;
  items.push_back(std::move(i));
}

void Panel::circle(Point c, double r, int layer) {
  std::vector<Point> pts;
  for (int k = 0; k < 32; ++k) pts.push_back({c.x + r * std::cos(2 * kPi * k / 32), c.y + r * std::sin(2 * kPi * k / 32)});
  poly(pts, layer, true);
}

// align: 0 centred on `at`, -1 starting there, 1 ending there.
void Panel::text(Point at, const std::string& s, int layer, double height, double angle, int align, bool bold) {
  if (s.empty()) return;
  layouts::Item i = item(layouts::Item::Text, layer);
  const double w = textWidth(s, height) * (bold ? 1.1 : 1), a = angle * kPi / 180, ux = std::cos(a), uy = std::sin(a);
  const double shift = align == 0 ? 0 : align < 0 ? w / 2 : -w / 2;
  i.at = {at.x + ux * shift, at.y + uy * shift};
  i.text = s;
  i.height = height;
  i.angleDeg = angle;
  i.bold = bold;
  for (double along : {-w / 2, w / 2})
    for (double up : {-0.5, height}) cover(i.at[0] + ux * along - uy * up, i.at[1] + uy * along + ux * up);
  items.push_back(std::move(i));
}

void Panel::arrow(Point tip, Point from, int layer) {
  const double dx = from.x - tip.x, dy = from.y - tip.y, l = std::hypot(dx, dy);
  if (l < 1e-9) return;
  const double ux = dx / l, uy = dy / l, len = 2.2, half = 0.4;
  layouts::Item i = item(layouts::Item::Fill, layer);
  i.paths.push_back({{tip.x, tip.y},
                     {tip.x + ux * len - uy * half, tip.y + uy * len + ux * half},
                     {tip.x + ux * len + uy * half, tip.y + uy * len - ux * half}});
  cover(tip.x, tip.y);
  items.push_back(std::move(i));
}

void Panel::leader(Point tip, Point at, const std::string& note) {
  const double w = textWidth(note);
  const bool left = at.x < tip.x;
  const Point shelf{left ? at.x + w : at.x, at.y - 0.8};
  line(tip, shelf, kDim);
  line({at.x, at.y - 0.8}, {at.x + w, at.y - 0.8}, kDim);
  arrow(tip, shelf);
  text({at.x, at.y}, note, kText, kTextH, 0, -1);
}

void Panel::weld(Point tip, Point at, const std::string& size, bool both, bool around, bool site) {
  const bool left = at.x < tip.x;
  const Point shelf{left ? at.x + 12 : at.x, at.y};
  line(tip, shelf, kDim);
  line({at.x, at.y}, {at.x + 12, at.y}, kDim);
  arrow(tip, shelf);
  // ISO 2553: the symbol under the line is for the arrow side.
  poly({{at.x + 6, at.y}, {at.x + 6, at.y - 3}, {at.x + 9, at.y}}, kDim);
  if (both) poly({{at.x + 6, at.y}, {at.x + 6, at.y + 3}, {at.x + 9, at.y}}, kDim);
  text({at.x + 4.5, at.y - 2.8}, size, kText, 2.2, 0, 1);
  if (around) circle(shelf, 1.2, kDim);
  if (site) {
    line(shelf, {shelf.x, shelf.y + 4}, kDim);
    layouts::Item f = item(layouts::Item::Fill, kDim);
    f.paths.push_back({{shelf.x, shelf.y + 4}, {shelf.x + 2.5, shelf.y + 3.2}, {shelf.x, shelf.y + 2.4}});
    items.push_back(std::move(f));
    cover(shelf.x + 2.5, shelf.y + 4);
  }
}

void Panel::dimAcross(const std::vector<double>& xs, const std::vector<double>& values, double from, double at) {
  if (xs.size() < 2) return;
  const double sign = at < from ? -1 : 1;
  for (double x : xs) line({x, from + sign * 1.0}, {x, at + sign * 1.2}, kDim);
  for (const Step& s : steps(xs, values)) {
    line({s.from, at}, {s.to, at}, kDim);
    const double room = s.to - s.from;
    if (room > 5) arrow({s.from, at}, {s.to, at}), arrow({s.to, at}, {s.from, at});
    else circle({s.from, at}, 0.35, kDim), circle({s.to, at}, 0.35, kDim);
    const double mid = (s.from + s.to) / 2;
    if (textWidth(s.text) < room - 1) text({mid, at + 0.8}, s.text, kDim);
    else text({mid + 1.2, at + 0.8}, s.text, kDim, kTextH, 90, -1);
  }
}

void Panel::dimUp(const std::vector<double>& ys, const std::vector<double>& values, double from, double at) {
  if (ys.size() < 2) return;
  const double sign = at < from ? -1 : 1;
  for (double y : ys) line({from + sign * 1.0, y}, {at + sign * 1.2, y}, kDim);
  for (const Step& s : steps(ys, values)) {
    line({at, s.from}, {at, s.to}, kDim);
    const double room = s.to - s.from;
    if (room > 5) arrow({at, s.from}, {at, s.to}), arrow({at, s.to}, {at, s.from});
    else circle({at, s.from}, 0.35, kDim), circle({at, s.to}, 0.35, kDim);
    const double mid = (s.from + s.to) / 2;
    if (textWidth(s.text) < room - 1) text({at - 0.8, mid}, s.text, kDim, kTextH, 90);
    else text({at - 1.2, mid - 1.2}, s.text, kDim, kTextH, 0, 1);
  }
}

void Panel::add(const Panel& other, double dx, double dy) {
  for (layouts::Item i : other.items) {
    for (auto& path : i.paths)
      for (auto& p : path) p[0] += dx, p[1] += dy;
    i.at[0] += dx, i.at[1] += dy;
    items.push_back(std::move(i));
  }
  if (!other.empty()) cover(other.x0 + dx, other.y0 + dy), cover(other.x1 + dx, other.y1 + dy);
}

Panel table(const std::string& title, const std::vector<std::string>& columns, const std::vector<std::vector<std::string>>& rows) {
  Panel p;
  std::vector<double> w;
  for (const auto& c : columns) w.push_back(textWidth(c) + 3);
  for (const auto& r : rows)
    for (std::size_t i = 0; i < r.size() && i < w.size(); ++i) w[i] = std::max(w[i], textWidth(r[i]) + 3);
  double total = 0;
  for (double v : w) total += v;
  const double h = 5;
  double y = 0;
  if (!title.empty()) p.text({0, -3.5}, title, kText, 3, 0, -1, true), y = -5;
  const double top = y;
  auto row = [&](const std::vector<std::string>& r, bool head) {
    double x = 0;
    for (std::size_t i = 0; i < w.size(); ++i) {
      if (i < r.size()) p.text({x + 1.5, y - 3.7}, r[i], kText, kTextH, 0, -1, head);
      x += w[i];
    }
    y -= h;
    p.line({0, y}, {total, y}, kDim);
  };
  p.line({0, top}, {total, top}, kDim);
  row(columns, true);
  for (const auto& r : rows) row(r, false);
  double x = 0;
  p.line({0, top}, {0, y}, kDim);
  for (double v : w) x += v, p.line({x, top}, {x, y}, kDim);
  return p;
}

layouts::Page page(double width, double height, const TitleBlock& block, const Panel& content) {
  layouts::Page out;
  out.name = block.mark;
  out.width = width, out.height = height;
  Panel all;
  const double m = 7;
  all.poly({{m, m}, {width - m, m}, {width - m, height - m}, {m, height - m}}, kFrame, true);
  // Title block, 180 x 32 in the lower right corner.
  const double x = width - m - 180, y = m;
  all.poly({{x, y}, {x + 180, y}, {x + 180, y + 32}, {x, y + 32}}, kFrame, true);
  all.line({x, y + 11}, {x + 180, y + 11}, kDim);
  all.line({x, y + 21}, {x + 180, y + 21}, kDim);
  all.line({x + 120, y}, {x + 120, y + 32}, kDim);
  auto cell = [&](double cx, double cy, const std::string& caption, const std::string& value, double h, double room) {
    all.text({cx + 1.5, cy + 7.3}, caption, kText, 1.6, 0, -1);
    std::string v = value;
    while (v.size() > 3 && textWidth(v, h) > room - 3) v.pop_back();
    all.text({cx + 1.5, cy + 2}, v, kText, h, 0, -1, true);
  };
  cell(x, y + 22, "PROJECT", block.project, 3.5, 120);
  cell(x, y + 11, "TITLE", block.title, 3, 120);
  cell(x, y, "NAME", block.name, 2.5, 60);
  all.line({x + 60, y}, {x + 60, y + 11}, kDim);
  cell(x + 60, y, "CLIENT", block.client, 2.5, 60);
  cell(x + 120, y + 22, "DRAWING", block.mark, 4.5, 60);
  cell(x + 120, y + 11, "SCALE / SHEET", block.scale + "  " + block.size, 2.8, 60);
  cell(x + 120, y, "DATE", block.date, 2.5, 30);
  all.line({x + 152, y}, {x + 152, y + 11}, kDim);
  cell(x + 152, y, "REV", block.revision.empty() ? "0" : block.revision, 3, 28);
  all.text({x + 1.5, y + 33.5}, "All sizes in mm. Do not scale the drawing.", kText, 1.8, 0, -1);
  all.add(content, 0, 0);
  layouts::Group g;
  g.items = std::move(all.items);
  out.groups.push_back(std::move(g));
  return out;
}

}  // namespace ak::steel::sheet
