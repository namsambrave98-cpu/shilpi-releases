// Layout pages as SVG and as pictures, and a file for every page.
#include <akriti/draft/text.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layouts.hpp>

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace ak::layouts {

// Dashes as a printer takes them: a dot is as long as the pen is wide.
std::vector<double> dashesFor(const Item& it) {
  std::vector<double> out;
  const double dot = std::max(it.pen.width, 0.1);
  for (std::size_t i = 0; i < it.dashes.size(); i += 2) {
    double on = it.dashes[i], off = i + 1 < it.dashes.size() ? it.dashes[i + 1] : 0;
    if (on < dot) off = std::max(off - (dot - on), 0.0), on = dot;
    out.push_back(on), out.push_back(off);
  }
  return out;
}
namespace {

constexpr double kPi = 3.14159265358979323846;

void collect(void* to, void* data, int n) { static_cast<std::string*>(to)->append(static_cast<char*>(data), std::size_t(n)); }

bool closes(const Item& it, const std::vector<P2>& p) {
  return it.closed || (p.size() > 2 && std::hypot(p.front()[0] - p.back()[0], p.front()[1] - p.back()[1]) < 1e-6);
}

// ---- SVG
std::string n(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.4f", v);
  std::string s = b;
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s == "-0" ? "0" : s;
}
std::string xml(const std::string& s) {
  std::string o;
  for (char c : s)
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if ((unsigned char)c >= 32) o += c;
  return o;
}
std::string base64(const std::string& s) {
  static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string o;
  o.reserve(s.size() * 4 / 3 + 4);
  for (std::size_t i = 0; i < s.size(); i += 3) {
    unsigned v = (unsigned char)s[i] << 16;
    if (i + 1 < s.size()) v |= unsigned((unsigned char)s[i + 1]) << 8;
    if (i + 2 < s.size()) v |= (unsigned char)s[i + 2];
    o += k[v >> 18], o += k[(v >> 12) & 63];
    o += i + 1 < s.size() ? k[(v >> 6) & 63] : '=';
    o += i + 2 < s.size() ? k[v & 63] : '=';
  }
  return o;
}

// ---- pictures: shapes cut into spans, five rows to a pixel, with the exact share across
struct Canvas {
  Picture& out;
  double k;                            // pixels for a mm
  double height;                       // of the page, mm
  double cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;   // the frame nothing draws outside of, pixels
  struct Edge {
    double x0, y0, x1, y1;             // y0 < y1
    int way;
  };
  std::vector<Edge> edges;
  std::vector<float> cover;

  P2 at(const P2& p) const { return {p[0] * k, (height - p[1]) * k}; }
  void clipTo(const std::optional<Rect>& r) {
    cx0 = 0, cy0 = 0, cx1 = out.width, cy1 = out.height;
    if (!r) return;
    cx0 = std::max(cx0, r->x0 * k), cx1 = std::min(cx1, r->x1 * k);
    cy0 = std::max(cy0, (height - r->y1) * k), cy1 = std::min(cy1, (height - r->y0) * k);
  }
  // A closed loop in pixels. `turn`: always the same way round, so that loops of a nonzero shape add up.
  void loop(const std::vector<P2>& p, bool turn = false) {
    double area = 0;
    for (std::size_t i = 0; i < p.size(); ++i) area += p[i][0] * p[(i + 1) % p.size()][1] - p[(i + 1) % p.size()][0] * p[i][1];
    const int side = turn && area < 0 ? -1 : 1;
    for (std::size_t i = 0; i < p.size(); ++i) {
      const P2 &a = p[i], &b = p[(i + 1) % p.size()];
      if (a[1] == b[1] || !std::isfinite(a[0] + a[1] + b[0] + b[1])) continue;
      if (a[1] < b[1]) edges.push_back({a[0], a[1], b[0], b[1], side});
      else edges.push_back({b[0], b[1], a[0], a[1], -side});
    }
  }
  void line(const std::vector<P2>& p, double width, bool closed, bool round) {
    const double r = width / 2;
    const std::size_t m = p.size(), segs = closed ? m : m - 1;
    for (std::size_t i = 0; i < segs; ++i) {
      const P2 &a = p[i], &b = p[(i + 1) % m];
      const double dx = b[0] - a[0], dy = b[1] - a[1], l = std::hypot(dx, dy);
      if (l < 1e-9) continue;
      const double ux = -dy / l * r, uy = dx / l * r;
      loop({{a[0] + ux, a[1] + uy}, {b[0] + ux, b[1] + uy}, {b[0] - ux, b[1] - uy}, {a[0] - ux, a[1] - uy}}, true);
    }
    if (width < 1.6) return;           // corners smaller than a pixel are not seen
    const int sides = std::clamp(int(width * 1.5), 8, 32);
    for (std::size_t i = 0; i < m; ++i) {
      if (!closed && !round && (i == 0 || i + 1 == m)) continue;
      std::vector<P2> c;
      for (int j = 0; j < sides; ++j) c.push_back({p[i][0] + r * std::cos(2 * kPi * j / sides), p[i][1] + r * std::sin(2 * kPi * j / sides)});
      loop(c, true);
    }
  }
  void paint(const Color& c, bool nonzero, double strength = 1) {
    constexpr int kRows = 5;
    if (edges.empty()) return;
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.y0 < b.y0; });
    double bottom = -1e300;
    for (auto& e : edges) bottom = std::max(bottom, e.y1);
    const int y0 = std::max(0, int(std::floor(std::max(edges.front().y0, cy0)))), y1 = std::min(out.height, int(std::ceil(std::min(bottom, cy1))));
    cover.assign(std::size_t(out.width), 0);
    std::vector<std::size_t> live;
    std::size_t next = 0;
    std::vector<std::pair<double, int>> cross;
    for (int y = y0; y < y1; ++y) {
      int lo = out.width, hi = -1;
      while (next < edges.size() && edges[next].y0 < y + 1) live.push_back(next++);
      std::erase_if(live, [&](std::size_t i) { return edges[i].y1 <= y; });
      if (live.empty()) continue;
      for (int row = 0; row < kRows; ++row) {
        const double v = y + (row + 0.5) / kRows;
        if (v < cy0 || v >= cy1) continue;
        cross.clear();
        for (auto i : live) {
          const Edge& e = edges[i];
          if (v < e.y0 || v >= e.y1) continue;
          cross.push_back({e.x0 + (e.x1 - e.x0) * (v - e.y0) / (e.y1 - e.y0), e.way});
        }
        std::sort(cross.begin(), cross.end());
        int wind = 0;
        for (std::size_t i = 0; i + 1 < cross.size(); ++i) {
          wind += cross[i].second;
          if (nonzero ? wind == 0 : i % 2 == 1) continue;
          const double a = std::max(cross[i].first, cx0), b = std::min(cross[i + 1].first, cx1);
          if (b <= a) continue;
          const int xa = int(a), xb = std::min(int(b), out.width - 1);
          lo = std::min(lo, xa), hi = std::max(hi, xb);
          if (xa == xb) {
            cover[std::size_t(xa)] += float((b - a) / kRows);
          } else {
            cover[std::size_t(xa)] += float((xa + 1 - a) / kRows);
            for (int x = xa + 1; x < xb; ++x) cover[std::size_t(x)] += 1.f / kRows;
            cover[std::size_t(xb)] += float((b - xb) / kRows);
          }
        }
      }
      for (int x = lo; x <= hi; ++x) {
        const float f = std::min(cover[std::size_t(x)], 1.f) * float(strength);
        cover[std::size_t(x)] = 0;
        if (f <= 0) continue;
        std::uint8_t* px = &out.rgb[(std::size_t(y) * out.width + x) * 3];
        const std::uint8_t to[3] = {c.r, c.g, c.b};
        for (int j = 0; j < 3; ++j) px[j] = std::uint8_t(std::lround(px[j] + (to[j] - px[j]) * f));
      }
    }
    edges.clear();
  }
  void image(const Item& it) {
    if (!it.rgb || it.pxW <= 0 || it.pxH <= 0) return;
    const bool turned = it.across[0] != 0 || it.across[1] != 0 || it.up[0] != 0 || it.up[1] != 0;
    const P2 u = turned ? it.across : P2{it.w, 0}, v = turned ? it.up : P2{0, it.h};
    const double det = u[0] * v[1] - u[1] * v[0];
    if (std::abs(det) < 1e-12) return;
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
    for (const P2 c : {P2{0, 0}, u, v, P2{u[0] + v[0], u[1] + v[1]}}) {
      const P2 q = at({it.at[0] + c[0], it.at[1] + c[1]});
      for (int j = 0; j < 2; ++j) lo[j] = std::min(lo[j], q[std::size_t(j)]), hi[j] = std::max(hi[j], q[std::size_t(j)]);
    }
    const int x0 = std::max({0, int(std::floor(lo[0])), int(std::lround(cx0))}), x1 = std::min({out.width, int(std::ceil(hi[0])), int(std::lround(cx1))});
    const int y0 = std::max({0, int(std::floor(lo[1])), int(std::lround(cy0))}), y1 = std::min({out.height, int(std::ceil(hi[1])), int(std::lround(cy1))});
    std::vector<std::vector<P2>> cut;
    for (auto& l : it.paths) {
      cut.emplace_back();
      for (auto& q : l) cut.back().push_back(at(q));
    }
    auto within = [&](double x, double y) {
      if (cut.empty()) return true;
      bool in = false;
      for (auto& l : cut)
        for (std::size_t i = 0, j = l.size() - 1; i < l.size(); j = i++)
          if ((l[i][1] > y) != (l[j][1] > y) && x < (l[j][0] - l[i][0]) * (y - l[i][1]) / (l[j][1] - l[i][1]) + l[i][0]) in = !in;
      return in;
    };
    const bool masked = it.mask && it.mask->size() == std::size_t(it.pxW) * it.pxH;
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x) {
        if (!within(x + 0.5, y + 0.5)) continue;
        // Average the picture's dots under this one: a few samples are enough.
        double sum[3] = {0, 0, 0}, solid = 0;
        int n = 0;
        const int s = std::clamp(int(std::ceil(it.pxW / std::max(std::hypot(u[0], u[1]) * k, 1.0))), 1, 4);
        for (int a = 0; a < s; ++a)
          for (int b = 0; b < s; ++b) {
            const double px = (x + (a + 0.5) / s) / k - it.at[0], py = height - (y + (b + 0.5) / s) / k - it.at[1];
            const double across = (px * v[1] - py * v[0]) / det, along = (u[0] * py - u[1] * px) / det;
            if (across < 0 || across >= 1 || along < 0 || along >= 1) continue;
            const std::size_t at_ = std::size_t(std::min(it.pxH - 1, int((1 - along) * it.pxH))) * it.pxW + std::size_t(std::min(it.pxW - 1, int(across * it.pxW)));
            const double m = masked ? (*it.mask)[at_] / 255.0 : 1.0;
            for (int j = 0; j < 3; ++j) sum[j] += (*it.rgb)[at_ * 3 + std::size_t(j)] * m;
            solid += m, ++n;
          }
        if (!n || solid <= 0) continue;
        const double f = solid / (s * s) * it.alpha / 255.0;
        std::uint8_t* p = &out.rgb[(std::size_t(y) * out.width + x) * 3];
        for (int j = 0; j < 3; ++j) p[j] = std::uint8_t(std::lround(p[j] + (sum[j] / solid - p[j]) * f));
      }
  }
  void text(const Item& it) {
    const std::string face = it.bold ? "Arial Bold" : "Arial";
    const draft::Font& f = draft::fontNamed(face);
    const auto str = draft::decode(it.text);
    double w = 0;
    for (auto ch : str) w += f.advance(ch) * it.height;
    double x = -w / 2;
    const double c = std::cos(it.angleDeg * kPi / 180), s = std::sin(it.angleDeg * kPi / 180);
    auto to = [&](const auto& q) {
      const double u = x + q.x * it.height, v = q.y * it.height;
      return at({it.at[0] + u * c - v * s, it.at[1] + u * s + v * c});
    };
    const int detail = it.height * k > 12 ? 2 : 1;
    for (auto ch : str) {
      if (f.stroke()) {
        for (auto& p : f.strokes(ch, detail)) {
          std::vector<P2> l;
          for (auto& q : p) l.push_back(to(q));
          if (l.size() > 1) line(l, std::max(it.height * 0.1 * k, 0.8), false, true);
        }
      } else {
        for (auto& q : f.fill(ch, detail)) loop({to(q[0]), to(q[1]), to(q[2]), to(q[3])}, true);
      }
      x += f.advance(ch) * it.height;
    }
    paint(it.pen.color, true, it.alpha / 255.0);
  }
};

std::uint32_t crc(const std::string& s) {
  std::uint32_t c = 0xFFFFFFFFu;
  for (unsigned char b : s) {
    c ^= b;
    for (int i = 0; i < 8; ++i) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
  }
  return ~c;
}
std::string be32(std::uint32_t v) { return {char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; }

// Files say how large the picture is on paper, so that it comes out at the page's size elsewhere.
std::string pngOf(const std::uint8_t* rgb, int w, int h, double dpi) {
  std::string out;
  if (!stbi_write_png_to_func(collect, &out, w, h, 3, rgb, w * 3) || out.size() < 33) throw std::runtime_error("the picture could not be made");
  const auto perMetre = std::uint32_t(std::lround(dpi / 0.0254));
  const std::string body = "pHYs" + be32(perMetre) + be32(perMetre) + std::string(1, '\1');
  out.insert(33, be32(9) + body + be32(crc(body)));      // after the header
  return out;
}
// A picture item with its see-through parts.
std::string pngWith(const Item& it) {
  std::string out;
  if (it.mask && it.mask->size() == std::size_t(it.pxW) * it.pxH) {
    std::vector<std::uint8_t> rgba(std::size_t(it.pxW) * it.pxH * 4);
    for (std::size_t i = 0; i < it.mask->size(); ++i) {
      for (int j = 0; j < 3; ++j) rgba[i * 4 + j] = (*it.rgb)[i * 3 + j];
      rgba[i * 4 + 3] = (*it.mask)[i];
    }
    if (!stbi_write_png_to_func(collect, &out, it.pxW, it.pxH, 4, rgba.data(), it.pxW * 4)) throw std::runtime_error("the picture could not be made");
    return out;
  }
  if (!stbi_write_png_to_func(collect, &out, it.pxW, it.pxH, 3, it.rgb->data(), it.pxW * 3)) throw std::runtime_error("the picture could not be made");
  return out;
}
std::string jpgOf(const std::uint8_t* rgb, int w, int h, double dpi) {
  std::string out;
  if (!stbi_write_jpg_to_func(collect, &out, w, h, 3, rgb, 95) || out.size() < 20) throw std::runtime_error("the picture could not be made");
  if (out.compare(6, 4, "JFIF") == 0) {
    const int d = std::clamp(int(std::lround(dpi)), 1, 65535);
    out[13] = 1, out[14] = out[16] = char(d >> 8), out[15] = out[17] = char(d & 255);
  }
  return out;
}

std::string ending(const std::string& path) {
  const auto dot = path.rfind('.');
  if (dot == std::string::npos || path.find_first_of("/\\", dot) != std::string::npos) return "";
  std::string e = path.substr(dot + 1);
  for (auto& c : e) c = char(std::tolower((unsigned char)c));
  return e;
}

}  // namespace

std::string svg(const Document& doc, const Page& p, const PrintOptions&) {
  auto y = [&](double v) { return n(p.height - v); };
  std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\"" + n(p.width) +
                  "mm\" height=\"" + n(p.height) + "mm\" viewBox=\"0 0 " + n(p.width) + " " + n(p.height) + "\">\n<title>" + xml(p.name) + "</title>\n<rect width=\"" +
                  n(p.width) + "\" height=\"" + n(p.height) + "\" fill=\"#ffffff\"/>\n";
  auto path = [&](const std::vector<P2>& l, bool closed) {
    std::string d;
    for (std::size_t i = 0; i < l.size(); ++i) d += (i ? "L" : "M") + n(l[i][0]) + " " + y(l[i][1]);
    return d + (closed ? "Z" : "");
  };
  int clips = 0;
  for (auto& g : p.groups) {
    if (g.outline.size() > 2) {
      const std::string id = "c" + std::to_string(++clips);
      o += "<clipPath id=\"" + id + "\"><path d=\"" + path(g.outline, true) + "\"/></clipPath>\n<g clip-path=\"url(#" + id + ")\">\n";
    }
    if (g.clip) {
      const std::string id = "c" + std::to_string(++clips);
      o += "<clipPath id=\"" + id + "\"><rect x=\"" + n(g.clip->x0) + "\" y=\"" + y(g.clip->y1) + "\" width=\"" + n(g.clip->width()) + "\" height=\"" + n(g.clip->height()) +
           "\"/></clipPath>\n<g clip-path=\"url(#" + id + ")\">\n";
    } else {
      o += "<g>\n";
    }
    LayerId on = kNoLayer;
    for (auto& it : g.items) {
      const LayerId want = doc.layer(it.layer) ? it.layer : kNoLayer;
      if (want != on) {
        if (on != kNoLayer) o += "</g>\n";
        if (want != kNoLayer) o += "<g data-layer=\"" + xml(doc.layerPath(want)) + "\">\n";
        on = want;
      }
      const std::string c = it.pen.color.toHex();
      if (it.alpha < 255) o += "<g opacity=\"" + n(it.alpha / 255.0) + "\">\n";
      if (it.kind == Item::Stroke) {
        o += "<path fill=\"none\" stroke=\"" + c + "\" stroke-width=\"" + n(it.pen.width <= 0.001 ? 0.05 : it.pen.width) + "\" stroke-linejoin=\"round\"";
        if (it.dashes.empty()) o += " stroke-linecap=\"round\"";
        else {
          o += " stroke-dasharray=\"";
          for (auto d : dashesFor(it)) o += n(d) + " ";
          o.back() = '"';
        }
        o += " d=\"";
        for (auto& l : it.paths) o += path(l, closes(it, l));
        o += "\"/>\n";
      } else if (it.kind == Item::Fill) {
        o += "<path fill=\"" + c + "\"" + (it.nonzero ? "" : " fill-rule=\"evenodd\"") + " d=\"";
        for (auto& l : it.paths) o += path(l, true);
        o += "\"/>\n";
      } else if (it.kind == Item::Text) {
        const std::string at = "x=\"" + n(it.at[0]) + "\" y=\"" + y(it.at[1]) + "\"";
        o += "<text " + at + " font-family=\"Arial, Helvetica, sans-serif\" font-size=\"" + n(it.height / 0.716) + "\"" + (it.bold ? " font-weight=\"bold\"" : "") +
             " text-anchor=\"middle\" fill=\"" + c + "\" xml:space=\"preserve\"";
        if (it.angleDeg != 0) o += " transform=\"rotate(" + n(-it.angleDeg) + " " + n(it.at[0]) + " " + y(it.at[1]) + ")\"";
        o += ">" + xml(it.text) + "</text>\n";
      } else if (it.rgb && it.pxW > 0 && it.pxH > 0) {
        const bool turned = it.across[0] != 0 || it.across[1] != 0 || it.up[0] != 0 || it.up[1] != 0;
        const P2 u = turned ? it.across : P2{it.w, 0}, v = turned ? it.up : P2{0, it.h};
        const std::string data = base64(pngWith(it));
        std::string clip;
        if (!it.paths.empty()) {
          const std::string id = "c" + std::to_string(++clips);
          o += "<clipPath id=\"" + id + "\"><path d=\"";
          for (auto& l : it.paths) o += path(l, true);
          o += "\"/></clipPath>\n";
          clip = " clip-path=\"url(#" + id + ")\"";
        }
        // The picture's own unit square onto its parallelogram, top row first.
        o += "<g" + clip + "><image x=\"0\" y=\"0\" width=\"1\" height=\"1\" preserveAspectRatio=\"none\" transform=\"matrix(" + n(u[0]) + " " + n(-u[1]) + " " +
             n(-v[0]) + " " + n(v[1]) + " " + n(it.at[0] + v[0]) + " " + y(it.at[1] + v[1]) + ")\" xlink:href=\"data:image/png;base64," + data + "\"/></g>\n";
      }
      if (it.alpha < 255) o += "</g>\n";
    }
    if (on != kNoLayer) o += "</g>\n";
    o += "</g>\n";
    if (g.outline.size() > 2) o += "</g>\n";
  }
  return o + "</svg>\n";
}

Picture picture(const Page& p, double dpi) {
  const double k = dpi / 25.4;
  Picture out;
  out.width = int(std::lround(p.width * k)), out.height = int(std::lround(p.height * k));
  if (!(dpi > 0) || out.width < 1 || out.height < 1) throw GeometryError("the picture would have no size");
  if (double(out.width) * out.height > 4e8) throw GeometryError("the picture would be " + std::to_string(out.width) + " x " + std::to_string(out.height) + " pixels; use fewer dots per inch");
  out.rgb.assign(std::size_t(out.width) * out.height * 3, 255);
  Canvas c{out, k, p.height};
  for (auto& g : p.groups) {
    c.clipTo(g.clip);
    // A shaped frame: what is drawn goes onto a copy, and only what lies inside the shape is kept.
    std::vector<std::uint8_t> before;
    if (g.outline.size() > 2) before = out.rgb;
    for (auto& it : g.items) {
      if (it.kind == Item::Image) {
        c.image(it);
      } else if (it.kind == Item::Text) {
        c.text(it);
      } else if (it.kind == Item::Fill) {
        for (auto& l : it.paths) {
          std::vector<P2> q;
          for (auto& x : l) q.push_back(c.at(x));
          c.loop(q);
        }
        c.paint(it.pen.color, it.nonzero, it.alpha / 255.0);
      } else {
        const double w = std::max(it.pen.width * k, 1.0);
        for (auto& l : it.paths) {
          if (l.size() < 2) continue;
          if (it.dashes.empty()) {
            std::vector<P2> q;
            for (auto& x : l) q.push_back(c.at(x));
            c.line(q, w, closes(it, l), true);
          } else {
            std::vector<Vec3> run;
            for (auto& x : l) run.push_back({x[0], x[1], 0});
            if (it.closed) run.push_back(run.front());
            for (auto& part : dashPath(run, dashesFor(it), 1)) {
              std::vector<P2> q;
              for (auto& x : part) q.push_back(c.at({x.x, x.y}));
              if (q.size() > 1) c.line(q, w, false, false);
            }
          }
        }
        c.paint(it.pen.color, true, it.alpha / 255.0);
      }
    }
    if (!before.empty()) {
      std::vector<P2> edge;
      for (auto& q : g.outline) edge.push_back(c.at(q));
      for (int y = 0; y < out.height; ++y) {
        std::vector<double> xs;
        const double v = y + 0.5;
        for (std::size_t i = 0, j = edge.size() - 1; i < edge.size(); j = i++)
          if ((edge[i][1] > v) != (edge[j][1] > v)) xs.push_back((edge[j][0] - edge[i][0]) * (v - edge[i][1]) / (edge[j][1] - edge[i][1]) + edge[i][0]);
        std::sort(xs.begin(), xs.end());
        std::size_t next = 0;
        bool in = false;
        for (int x = 0; x < out.width; ++x) {
          while (next < xs.size() && xs[next] < x + 0.5) ++next, in = !in;
          if (!in)
            for (int j = 0; j < 3; ++j) out.rgb[(std::size_t(y) * out.width + x) * 3 + j] = before[(std::size_t(y) * out.width + x) * 3 + j];
        }
      }
    }
  }
  return out;
}

std::vector<std::string> exportPages(const Document& doc, const std::vector<Page>& pages, const std::string& path, const PrintOptions& opt) {
  if (pages.empty()) throw GeometryError("there are no layouts to export");
  const std::string e = ending(path);
  if (e != "pdf" && e != "svg" && e != "png" && e != "jpg" && e != "jpeg") throw GeometryError("pages can be written as .pdf, .svg, .png or .jpg");
  const std::string stem = path.substr(0, path.size() - e.size() - 1);
  std::vector<std::string> out;
  for (std::size_t i = 0; i < pages.size(); ++i) {
    std::string name = path;
    if (pages.size() > 1) {
      std::string safe;
      for (char c : pages[i].name) safe += (unsigned char)c < 32 || std::string("<>:\"/\\|?*").find(c) != std::string::npos ? '-' : c;
      while (!safe.empty() && (safe.back() == ' ' || safe.back() == '.')) safe.pop_back();
      std::string number = std::to_string(i + 1);
      number.insert(0, std::to_string(pages.size()).size() - number.size(), '0');   // they sort in page order
      name = stem + " " + number + (safe.empty() ? "" : " " + safe) + "." + e;
    }
    std::string data;
    if (e == "pdf") data = pdf(doc, {pages[i]}, opt);
    else if (e == "svg") data = svg(doc, pages[i], opt);
    else {
      const Picture p = picture(pages[i], opt.dpi);
      data = e == "png" ? pngOf(p.rgb.data(), p.width, p.height, opt.dpi) : jpgOf(p.rgb.data(), p.width, p.height, opt.dpi);
    }
    std::ofstream f(std::filesystem::u8path(name), std::ios::binary);
    f.write(data.data(), std::streamsize(data.size()));
    f.close();
    if (!f) throw std::runtime_error("could not write " + name);
    out.push_back(name);
  }
  return out;
}

// ---- print settings by name

namespace {
constexpr const char* kSetup = "akriti.print.";
const char* kColors[] = {"PrintColor", "DisplayColor", "BlackAndWhite", "BlackOnly"};
// Every setting under its name, to write or to read.
template <class F>
void eachSetting(PrintOptions& o, F&& f) {
  f("WidthScale", o.widthScale), f("Linetypes", o.linetypes), f("Dpi", o.dpi), f("Vector", o.vector);
  f("LockedObjects", o.lockedObjects), f("OnlySelected", o.onlySelected), f("PdfLayers", o.pdfLayers), f("Margins", o.margins);
  f("PatternScale", o.patternScale), f("PointSize", o.pointSize), f("DotHeight", o.dotHeight), f("Top", o.top), f("Bottom", o.bottom);
  f("PlotStyles", o.plotStyles), f("CutMarks", o.cutMarks), f("Bleed", o.bleed);
}
}  // namespace

std::string optionsText(const PrintOptions& opt) {
  PrintOptions o = opt;
  std::ostringstream s;
  s.precision(12);
  s << "Color=" << kColors[int(o.color)] << "\n";
  if (o.defaultWidth) s << "DefaultWidth=" << *o.defaultWidth << "\n";
  eachSetting(o, [&](const char* name, auto& v) {
    if constexpr (std::is_same_v<std::decay_t<decltype(v)>, std::string>) {
      std::string line = v;
      std::replace(line.begin(), line.end(), '\n', ' ');
      s << name << "=" << line << "\n";
    } else {
      s << name << "=" << v << "\n";
    }
  });
  return s.str();
}

PrintOptions optionsFrom(const std::string& text) {
  PrintOptions o;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) {
    const auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
    if (key == "Color")
      for (int i = 0; i < 4; ++i)
        if (value == kColors[i]) o.color = ColorMode(i);
    if (key == "DefaultWidth")
      if (const double w = std::atof(value.c_str()); w > 0) o.defaultWidth = std::min(w, 10.0);
    eachSetting(o, [&](const char* name, auto& v) {
      using T = std::decay_t<decltype(v)>;
      if (key != name) return;
      if constexpr (std::is_same_v<T, std::string>) v = value;
      else if constexpr (std::is_same_v<T, bool>) v = value == "1";
      else {
        std::istringstream num(value);
        if (T x{}; num >> x) v = x;
      }
    });
  }
  o.dpi = std::clamp(o.dpi, 72.0, 1200.0), o.widthScale = std::clamp(o.widthScale, 0.01, 100.0);
  o.patternScale = std::clamp(o.patternScale, 1e-6, 1e6), o.pointSize = std::clamp(o.pointSize, 0.0, 100.0), o.dotHeight = std::clamp(o.dotHeight, 0.1, 100.0);
  o.bleed = std::clamp(o.bleed, 0.0, 50.0);
  return o;
}

std::vector<std::string> setups(const Document& doc) {
  std::vector<std::string> out;
  const std::string prefix = kSetup;
  for (auto& [k, v] : doc.state().notes)
    if (k.rfind(prefix, 0) == 0 && !v.empty()) out.push_back(k.substr(prefix.size()));
  return out;
}

void saveSetup(Document& doc, const std::string& name, const PrintOptions* opt) {
  if (name.empty()) throw GeometryError("print settings need a name");
  if (!opt) return setup(doc, name), doc.removeNote(kSetup + name);
  doc.setNote(kSetup + name, optionsText(*opt));
}

PrintOptions setup(const Document& doc, const std::string& name) {
  auto it = doc.state().notes.find(kSetup + name);
  if (it == doc.state().notes.end() || it->second.empty()) throw GeometryError("there are no print settings called " + name);
  return optionsFrom(it->second);
}

}  // namespace ak::layouts
