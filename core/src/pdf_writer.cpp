// Layout pages as PDF. The page is written in mm (one matrix turns mm into points), so
// widths, dashes and scaled lengths in the file are the numbers the layout has.
#include <akriti/draft/text.hpp>
#include <akriti/layouts.hpp>
#include <akriti/layers.hpp>
#include <akriti/sheets.hpp>
#include <akriti/version.hpp>

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace ak::layouts {

namespace {

constexpr double kPt = 72 / 25.4;             // points in a mm
constexpr double kCap = 0.718;                // height of Helvetica's capitals for a size of 1

// Shortest text for a number: 4 decimals of a mm are a tenth of a micrometre.
std::string n(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.4f", v);
  std::string s = b;
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s == "-0" ? "0" : s;
}

std::string packed(const std::string& raw, std::string& filter, bool on = true) {
  int len = 0;
  auto* z = on && raw.size() < 2000000000 && !raw.empty()
                ? stbi_zlib_compress(reinterpret_cast<unsigned char*>(const_cast<char*>(raw.data())), int(raw.size()), &len, 6) : nullptr;
  if (!z) return filter.clear(), raw;
  std::string out(reinterpret_cast<char*>(z), std::size_t(len));
  STBIW_FREE(z);
  filter = " /Filter /FlateDecode";
  return out;
}

// The letters a PDF reader's own Helvetica has. Empty when the text holds any other.
std::string winAnsi(const std::string& s) {
  static const std::pair<char32_t, unsigned char> extra[] = {{0x20AC, 0x80}, {0x2026, 0x85}, {0x2018, 0x91}, {0x2019, 0x92}, {0x201C, 0x93},
                                                             {0x201D, 0x94}, {0x2022, 0x95}, {0x2013, 0x96}, {0x2014, 0x97}, {0x2122, 0x99}};
  std::string out;
  for (char32_t c : draft::decode(s)) {
    if ((c >= 32 && c < 127) || (c >= 0xA0 && c <= 0xFF)) {
      out += char(c);
      continue;
    }
    if (c == 0x2300) c = 0xD8;                 // the diameter sign, as the slashed O drawings use
    auto* e = std::find_if(std::begin(extra), std::end(extra), [&](auto& x) { return x.first == c; });
    if (e != std::end(extra)) out += char(e->second);
    else if (c == 0xD8) out += char(0xD8);
    else return {};
  }
  return out;
}

std::string utf16(const std::string& s) {
  std::string o = "<FEFF";
  char b[8];
  for (char32_t c : draft::decode(s)) {
    if (c > 0xFFFF) {
      std::snprintf(b, sizeof b, "%04X", unsigned(0xD800 + ((c - 0x10000) >> 10))), o += b;
      c = 0xDC00 + ((c - 0x10000) & 0x3FF);
    }
    std::snprintf(b, sizeof b, "%04X", unsigned(c)), o += b;
  }
  return o + ">";
}

struct Writer {
  std::string ops;
  // What is set in the page's graphics state, to write only changes.
  std::string pen, dash, cap, ink;

  std::string solid;
  std::set<int> through;               // see-through strengths used, for the page's resources
  void reset() { pen = dash = cap = ink = "?", solid = "255"; }
  void set(std::string& have, const std::string& want) {
    if (have != want) ops += &have == &solid ? "/A" + want + " gs\n" : want, have = want;
  }
  static std::string rgb(const Color& c, const char* op) {
    return n(c.r / 255.0) + " " + n(c.g / 255.0) + " " + n(c.b / 255.0) + " " + op + "\n";
  }
  void path(const std::vector<P2>& p, bool close) {
    std::string last;
    for (std::size_t i = 0; i < p.size(); ++i) {
      std::string at = n(p[i][0]) + " " + n(p[i][1]);
      if (at == last && i + 1 < p.size()) continue;
      ops += at + (i ? " l\n" : " m\n");
      last = at;
    }
    if (close) ops += "h\n";
  }

  void item(const Item& it) {
    if (it.alpha < 255) through.insert(it.alpha);
    else if (solid != "255") through.insert(255);
    set(solid, std::to_string(it.alpha));
    if (it.kind == Item::Stroke) {
      const double w = it.pen.width <= 0.001 ? 0 : it.pen.width;   // 0 = the thinnest the printer has
      set(ink, rgb(it.pen.color, "RG"));
      set(pen, n(w) + " w\n");
      std::string d = "[";
      if (!it.dashes.empty()) {
        // Dash lengths are exact, so their ends are cut straight. A dot is as long as the pen is wide.
        const double dot = std::max(w, 0.1);
        for (std::size_t i = 0; i < it.dashes.size(); i += 2) {
          double on = it.dashes[i], off = i + 1 < it.dashes.size() ? it.dashes[i + 1] : 0;
          if (on < dot) off = std::max(off - (dot - on), 0.0), on = dot;
          d += n(on) + " " + n(off) + " ";
        }
      }
      set(dash, d + "] 0 d\n");
      set(cap, it.dashes.empty() ? "1 J 1 j\n" : "0 J 1 j\n");
      for (auto& p : it.paths) {
        const bool closed = it.closed || (p.size() > 2 && std::hypot(p.front()[0] - p.back()[0], p.front()[1] - p.back()[1]) < 1e-6);
        path(p, closed);
        ops += "S\n";
      }
    } else if (it.kind == Item::Fill) {
      set(ink, rgb(it.pen.color, "rg"));
      for (auto& p : it.paths) path(p, true);
      ops += it.nonzero ? "f\n" : "f*\n";
      ink = "?";
    } else if (it.kind == Item::Text) {
      text(it);
    }
  }

  void text(const Item& it) {
    const double a = it.angleDeg * 3.14159265358979323846 / 180, c = std::cos(a), s = std::sin(a);
    set(ink, rgb(it.pen.color, "rg"));
    ink = "?";
    if (std::string t = winAnsi(it.text); !t.empty()) {
      const double size = it.height / kCap, half = sheets::textWidth(it.text, size) / 2;
      std::string esc;
      for (char ch : t) {
        if (ch == '(' || ch == ')' || ch == '\\') esc += '\\';
        esc += ch;
      }
      ops += (it.bold ? "BT /F2 " : "BT /F1 ") + n(size) + " Tf " + n(c) + " " + n(s) + " " + n(-s) + " " + n(c) + " " + n(it.at[0] - half * c) + " " +
             n(it.at[1] - half * s) + " Tm (" + esc + ") Tj ET\n";
      return;
    }
    // Other scripts and signs: the letters' outlines.
    const std::string arial = "Arial";
    const draft::Font& f = draft::fontNamed(arial);
    const auto str = draft::decode(it.text);
    double w = 0;
    for (auto ch : str) w += f.advance(ch) * it.height;
    double x = -w / 2;
    auto at = [&](double u, double v) {
      u = x + u * it.height, v = v * it.height;
      return n(it.at[0] + u * c - v * s) + " " + n(it.at[1] + u * s + v * c);
    };
    for (auto ch : str) {
      if (f.stroke()) {
        set(pen, n(it.height * 0.1) + " w\n"), set(dash, "[] 0 d\n"), set(cap, "1 J 1 j\n");
        ops += rgb(it.pen.color, "RG");
        for (auto& p : f.strokes(ch, 2)) {
          for (std::size_t i = 0; i < p.size(); ++i) ops += at(p[i].x, p[i].y) + (i ? " l\n" : " m\n");
          ops += "S\n";
        }
      } else {
        for (auto& q : f.fill(ch, 2)) {
          for (int i = 0; i < 4; ++i) ops += at(q[std::size_t(i)].x, q[std::size_t(i)].y) + (i ? " l\n" : " m\n");
          ops += "h\n";
        }
        ops += "f\n";
      }
      x += f.advance(ch) * it.height;
    }
  }
};

}  // namespace

namespace {

struct Layers {
  std::map<LayerId, std::string> names;
  std::vector<LayerId> order;
};

std::string write(const std::vector<Page>& pages, const PrintOptions& opt, const Layers& layers) {
  if (pages.empty()) throw std::runtime_error("there are no layouts to print");
  std::vector<std::string> body;               // object bodies, number = index + 1
  auto reserve = [&] { return body.emplace_back(), int(body.size()); };
  auto ref = [](int i) { return std::to_string(i) + " 0 R"; };
  auto stream = [&](const std::string& head, const std::string& data) {
    return "<< " + head + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
  };
  const int catalog = reserve(), tree = reserve(), font = reserve(), info = reserve(), bold = reserve();
  std::map<const void*, int> pictures;           // one object for a picture used on many pages
  body[std::size_t(font - 1)] = "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>";
  body[std::size_t(bold - 1)] = "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>";
  body[std::size_t(info - 1)] = "<< /Title " + utf16(pages.size() == 1 ? pages[0].name : "Layouts") + " /Producer " + utf16(buildInfo()) + " >>";

  // One switch in the reader for every layer that prints something.
  std::map<LayerId, int> groups;
  if (opt.pdfLayers)
    for (auto& p : pages)
      for (auto& g : p.groups)
        for (auto& it : g.items)
          if (it.layer != kNoLayer && !groups.count(it.layer) && layers.names.count(it.layer)) {
            int k = groups[it.layer] = reserve();
            body[std::size_t(k - 1)] = "<< /Type /OCG /Name " + utf16(layers.names.at(it.layer)) + " >>";
          }
  std::string props;
  for (auto& [id, k] : groups) props += "/L" + std::to_string(id) + " " + ref(k) + " ";

  std::string kids;
  std::vector<int> pageObj;
  bool huge = false;
  for (auto& p : pages) {
    // Readers stop at 200 inches a side; a larger page says that its unit is a larger one.
    const int unit = std::max(1, int(std::ceil(std::max(p.width, p.height) / 5080 - 1e-9)));
    huge |= unit > 1;
    Writer w;
    std::string images;
    {
      char b[80];
      std::snprintf(b, sizeof b, "%.8f 0 0 %.8f 0 0 cm\n", kPt / unit, kPt / unit);
      w.ops = b;
    }
    for (auto& g : p.groups) {
      w.ops += "q\n";
      w.reset();
      if (g.clip) w.ops += n(g.clip->x0) + " " + n(g.clip->y0) + " " + n(g.clip->width()) + " " + n(g.clip->height()) + " re W n\n";
      if (g.outline.size() > 2) w.path(g.outline, true), w.ops += "W n\n";
      LayerId on = kNoLayer;
      for (auto& it : g.items) {
        LayerId want = groups.count(it.layer) ? it.layer : kNoLayer;
        if (want != on) {
          if (on != kNoLayer) w.ops += "EMC\n";
          if (want != kNoLayer) w.ops += "/OC /L" + std::to_string(want) + " BDC\n";
          on = want;
        }
        if (it.kind != Item::Image) {
          w.item(it);
          continue;
        }
        if (!it.rgb || it.pxW <= 0 || it.pxH <= 0) continue;
        int& k = pictures[it.rgb.get()];
        if (!k) {
          const std::string size = "/Type /XObject /Subtype /Image /ColorSpace /DeviceRGB /BitsPerComponent 8 /Width " + std::to_string(it.pxW) +
                                   " /Height " + std::to_string(it.pxH);
          std::string soft;
          if (it.mask && it.mask->size() == std::size_t(it.pxW) * it.pxH) {
            const int m = reserve();
            std::string filter, data = packed(std::string(it.mask->begin(), it.mask->end()), filter);
            body[std::size_t(m - 1)] = stream("/Type /XObject /Subtype /Image /ColorSpace /DeviceGray /BitsPerComponent 8 /Width " + std::to_string(it.pxW) +
                                              " /Height " + std::to_string(it.pxH) + filter, data);
            soft = " /SMask " + ref(m);
          }
          k = reserve();
          if (std::size_t(it.pxW) * it.pxH < 3000000 || !soft.empty()) {
            std::string filter, data = packed(std::string(it.rgb->begin(), it.rgb->end()), filter);
            body[std::size_t(k - 1)] = stream(size + soft + filter, data);
          } else {                               // big shaded pictures: JPEG at a quality that hides nothing
            std::string data;
            stbi_write_jpg_to_func([](void* c, void* d, int l) { static_cast<std::string*>(c)->append(static_cast<char*>(d), std::size_t(l)); },
                                   &data, it.pxW, it.pxH, 3, it.rgb->data(), 95);
            body[std::size_t(k - 1)] = stream(size + " /Filter /DCTDecode", data);
          }
        }
        const std::string name = "/Im" + std::to_string(k);
        if (images.find(name + " ") == std::string::npos) images += name + " " + ref(k) + " ";
        if (it.alpha < 255) w.through.insert(it.alpha);
        else if (w.solid != "255") w.through.insert(255);
        w.set(w.solid, std::to_string(it.alpha));
        w.ops += "q ";
        if (!it.paths.empty()) {
          for (auto& loop : it.paths) w.path(loop, true);
          w.ops += "W n ";
        }
        const bool turned = it.across[0] != 0 || it.across[1] != 0 || it.up[0] != 0 || it.up[1] != 0;
        const P2 u = turned ? it.across : P2{it.w, 0}, v = turned ? it.up : P2{0, it.h};
        w.ops += n(u[0]) + " " + n(u[1]) + " " + n(v[0]) + " " + n(v[1]) + " " + n(it.at[0]) + " " + n(it.at[1]) + " cm " + name + " Do Q\n";
      }
      if (on != kNoLayer) w.ops += "EMC\n";
      w.ops += "Q\n";
    }
    std::string filter, data = packed(w.ops, filter, opt.compress);
    const int content = reserve();
    body[std::size_t(content - 1)] = stream(filter, data);
    const int page = reserve();
    char box[80];
    std::snprintf(box, sizeof box, "%.4f %.4f", p.width * kPt / unit, p.height * kPt / unit);
    std::string states;
    if (!w.through.empty()) {
      states = " /ExtGState << /A255 << /ca 1 /CA 1 >> ";
      for (int a : w.through)
        if (a < 255) states += "/A" + std::to_string(a) + " << /ca " + n(a / 255.0) + " /CA " + n(a / 255.0) + " >> ";
      states += ">>";
    }
    auto boxOf = [&](const char* name, const std::optional<Rect>& r) {
      if (!r) return std::string();
      char b[160];
      std::snprintf(b, sizeof b, " /%s [%.4f %.4f %.4f %.4f]", name, r->x0 * kPt / unit, r->y0 * kPt / unit, r->x1 * kPt / unit, r->y1 * kPt / unit);
      return std::string(b);
    };
    body[std::size_t(page - 1)] = "<< /Type /Page /Parent " + ref(tree) + " /MediaBox [0 0 " + box + "]" + boxOf("TrimBox", p.trim) + boxOf("BleedBox", p.bleed) +
                                  (unit > 1 ? " /UserUnit " + std::to_string(unit) : "") + " /Contents " + ref(content) +
                                  " /Resources << /Font << /F1 " + ref(font) + " /F2 " + ref(bold) + " >> /XObject << " + images + ">> /Properties << " + props + ">>" + states + " >> >>";
    kids += ref(page) + " ";
    pageObj.push_back(page);
  }
  body[std::size_t(tree - 1)] = "<< /Type /Pages /Count " + std::to_string(pages.size()) + " /Kids [ " + kids + "] >>";
  // The list of pages by name.
  const int marks = reserve();
  std::vector<int> mark;
  for (std::size_t i = 0; i < pages.size(); ++i) mark.push_back(reserve());
  for (std::size_t i = 0; i < pages.size(); ++i)
    body[std::size_t(mark[i] - 1)] = "<< /Title " + utf16(pages[i].name) + " /Parent " + ref(marks) + (i ? " /Prev " + ref(mark[i - 1]) : "") +
                                     (i + 1 < pages.size() ? " /Next " + ref(mark[i + 1]) : "") + " /Dest [" + ref(pageObj[i]) + " /Fit] >>";
  body[std::size_t(marks - 1)] = "<< /Type /Outlines /First " + ref(mark.front()) + " /Last " + ref(mark.back()) + " /Count " +
                                 std::to_string(mark.size()) + " >>";
  std::string oc;
  if (!groups.empty()) {
    std::string all, order;
    for (auto& [id, k] : groups) all += ref(k) + " ";
    for (auto id : layers.order)
      if (auto it = groups.find(id); it != groups.end()) order += ref(it->second) + " ";
    oc = " /OCProperties << /OCGs [ " + all + "] /D << /Order [ " + order + "] /ON [ " + all + "] >> >>";
  }
  body[std::size_t(catalog - 1)] = "<< /Type /Catalog /Pages " + ref(tree) + " /Outlines " + ref(marks) +
                                   (pages.size() > 1 ? " /PageMode /UseOutlines" : "") +
                                   " /ViewerPreferences << /PrintScaling /None /PickTrayByPDFSize true >>" + oc + " >>";
  std::string o = std::string(huge || !groups.empty() ? "%PDF-1.6" : "%PDF-1.4") + "\n%\xE2\xE3\xCF\xD3\n";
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
  return o + "trailer\n<< /Size " + std::to_string(at.size() + 1) + " /Root " + ref(catalog) + " /Info " + ref(info) + " >>\nstartxref\n" +
         std::to_string(xref) + "\n%%EOF\n";
}

}  // namespace

std::string pdf(const Document& doc, const std::vector<Page>& pages, const PrintOptions& opt) {
  Layers layers;
  for (auto& row : ak::layers::tree(doc, true)) layers.order.push_back(row.id);
  for (auto& p : pages)
    for (auto& g : p.groups)
      for (auto& it : g.items)
        if (it.layer != kNoLayer && !layers.names.count(it.layer) && doc.layer(it.layer)) layers.names[it.layer] = doc.layerPath(it.layer);
  return write(pages, opt, layers);
}

std::string pdf(const std::vector<Page>& pages, const PrintOptions& opt, const std::map<LayerId, std::string>& names) {
  Layers layers;
  layers.names = names;
  for (auto& [id, name] : names) layers.order.push_back(id);
  return write(pages, opt, layers);
}

std::string exportPdf(const Document& doc, const std::vector<LayoutId>& which, const std::string& path, const PrintOptions& opt) {
  std::vector<Page> pages;
  for (auto& l : doc.state().layouts)
    if (which.empty() || std::find(which.begin(), which.end(), l.id) != which.end()) pages.push_back(draw(doc, l.id, opt));
  savePdf(doc, pages, path, opt);
  return notes(pages);
}

void savePdf(const Document& doc, const std::vector<Page>& pages, const std::string& path, const PrintOptions& opt) {
  const std::string data = pdf(doc, pages, opt);
  std::ofstream f(std::filesystem::u8path(path), std::ios::binary);
  f.write(data.data(), std::streamsize(data.size()));
  f.close();                           // a full disk shows only now
  if (!f) throw std::runtime_error("could not write " + path);
}

}  // namespace ak::layouts
