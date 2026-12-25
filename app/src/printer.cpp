#if defined(_WIN32)
// Before everything else: other headers bring in a cut-down windows.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winspool.h>
#endif

#include "printer.hpp"

#include <akriti/layouts.hpp>

#if !defined(_WIN32)

namespace ak::app::printer {
bool available() { return false; }
std::vector<std::string> printers() { return {}; }
std::vector<Paper> papers(const std::string&) { return {}; }
bool driverSettings(Settings&) { return false; }
std::string print(const std::vector<layouts::Page>&, const std::string&, const Settings&) { return {}; }
}  // namespace ak::app::printer

#else

#include <akriti/plotting.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace ak::app::printer {

namespace {

std::wstring wide(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(std::size_t(std::max(n, 0)), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}
std::string utf8(const wchar_t* w, int len = -1) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
  std::string s(std::size_t(std::max(n, 0)), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr);
  while (!s.empty() && !s.back()) s.pop_back();
  return s;
}

std::wstring defaultPrinter() {
  DWORD n = 0;
  GetDefaultPrinterW(nullptr, &n);
  if (!n) return {};
  std::wstring name(n, L'\0');
  if (!GetDefaultPrinterW(name.data(), &n)) return {};
  name.resize(std::wcslen(name.c_str()));
  return name;
}

struct PrinterHandle {
  HANDLE h = nullptr;
  explicit PrinterHandle(const std::wstring& name) {
    if (!OpenPrinterW(const_cast<wchar_t*>(name.c_str()), &h, nullptr)) h = nullptr;
  }
  ~PrinterHandle() {
    if (h) ClosePrinter(h);
  }
};

std::wstring chosen(const Settings& s) {
  std::wstring name = s.printer.empty() ? defaultPrinter() : wide(s.printer);
  if (name.empty()) throw std::runtime_error("Windows has no printer set up");
  return name;
}

// The driver's settings for this printer: its defaults, or the ones kept in s.
std::vector<std::uint8_t> devmode(const Settings& s, const std::wstring& name, HWND window = nullptr, bool* cancelled = nullptr) {
  PrinterHandle p(name);
  if (!p.h) throw std::runtime_error("the printer " + utf8(name.c_str()) + " does not answer");
  const LONG size = DocumentPropertiesW(window, p.h, const_cast<wchar_t*>(name.c_str()), nullptr, nullptr, 0);
  if (size <= 0) throw std::runtime_error("the printer driver does not answer");
  std::vector<std::uint8_t> out(static_cast<std::size_t>(size), 0);
  auto* m = reinterpret_cast<DEVMODEW*>(out.data());
  if (DocumentPropertiesW(window, p.h, const_cast<wchar_t*>(name.c_str()), m, nullptr, DM_OUT_BUFFER) < 0)
    throw std::runtime_error("the printer driver does not answer");
  // Kept settings count only when they are this printer's.
  const bool kept = s.driver.size() == out.size() &&
                    std::wcsncmp(reinterpret_cast<const DEVMODEW*>(s.driver.data())->dmDeviceName, m->dmDeviceName, CCHDEVICENAME) == 0;
  std::vector<std::uint8_t> in = kept ? s.driver : out;
  DWORD mode = DM_OUT_BUFFER | DM_IN_BUFFER;
  if (cancelled) mode |= DM_IN_PROMPT;
  const LONG got = DocumentPropertiesW(window, p.h, const_cast<wchar_t*>(name.c_str()), m, reinterpret_cast<DEVMODEW*>(in.data()), mode);
  if (got < 0) throw std::runtime_error("the printer settings window failed");
  if (cancelled) *cancelled = got != IDOK;
  return out;
}

// Hands changed settings back to the driver: plotter drivers keep paper and size in their own part.
void merge(std::vector<std::uint8_t>& mode, const std::wstring& name) {
  PrinterHandle p(name);
  if (!p.h) return;
  std::vector<std::uint8_t> out(mode.size(), 0);
  if (DocumentPropertiesW(nullptr, p.h, const_cast<wchar_t*>(name.c_str()), reinterpret_cast<DEVMODEW*>(out.data()), reinterpret_cast<DEVMODEW*>(mode.data()),
                          DM_IN_BUFFER | DM_OUT_BUFFER) == IDOK)
    mode = std::move(out);
}

std::wstring portOf(const std::wstring& name) {
  PrinterHandle p(name);
  if (!p.h) return {};
  DWORD need = 0;
  GetPrinterW(p.h, 2, nullptr, 0, &need);
  std::vector<BYTE> b(need);
  if (!need || !GetPrinterW(p.h, 2, b.data(), need, &need)) return {};
  return reinterpret_cast<PRINTER_INFO_2W*>(b.data())->pPortName;
}

// The paper for a page: the one asked for by name, else the one already chosen in the driver's
// window when it is that size (borderless ones keep their own number), else one of the printer's of
// that size, else a size of its own (roll plotters take any). Never scaled.
void paper(DEVMODEW& m, const layouts::Page& p, const std::vector<Paper>& has, const std::string& asked) {
  const double w = std::min(p.width, p.height), h = std::max(p.width, p.height);
  auto fits = [&](const Paper& k) { return std::abs(k.width - w) < 1 && std::abs(k.height - h) < 1; };
  const Paper* use = nullptr;
  for (auto& k : has)
    if (!asked.empty() && k.name == asked) use = &k;
  if (!use && (m.dmFields & DM_PAPERSIZE))
    for (auto& k : has)
      if (k.id == m.dmPaperSize && fits(k)) use = &k;
  for (int turned = 0; turned < 2 && !use; ++turned)
    for (auto& k : has)
      if (!use && k.rotated == (turned == 1) && fits(k)) use = &k;
  const bool across = (p.width > p.height) != (use && use->rotated);
  m.dmOrientation = across ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
  if (m.dmFields & DM_SCALE) m.dmScale = 100;
  m.dmFields |= DM_ORIENTATION | DM_PAPERSIZE;
  m.dmFields &= ~DWORD(DM_PAPERLENGTH | DM_PAPERWIDTH | DM_FORMNAME);
  if (use) {
    m.dmPaperSize = short(use->id);
    return;
  }
  m.dmPaperSize = DMPAPER_USER;
  m.dmPaperWidth = short(std::min(32767.0, w * 10)), m.dmPaperLength = short(std::min(32767.0, h * 10));   // tenths of a mm
  m.dmFields |= DM_PAPERLENGTH | DM_PAPERWIDTH;
}

// Selects an object for as long as it lives, then puts the old one back and deletes it.
class Using {
 public:
  Using(HDC dc, HGDIOBJ o) : dc_(dc), mine_(o), old_(o ? SelectObject(dc, o) : nullptr) {}
  ~Using() {
    if (old_) SelectObject(dc_, old_);
    if (mine_) DeleteObject(mine_);
  }
  Using(const Using&) = delete;
  Using& operator=(const Using&) = delete;

 private:
  HDC dc_;
  HGDIOBJ mine_, old_;
};

// The dots of the printer, with mm of the page measured from its lower left corner. The page is
// placed in the middle of the paper and stretched by the calibration about its own middle.
class Painter {
 public:
  Painter(HDC dc, const layouts::Page& p, const Settings& s) : dc_(dc), height_(p.height) {
    const double dx = GetDeviceCaps(dc, LOGPIXELSX) / 25.4, dy = GetDeviceCaps(dc, LOGPIXELSY) / 25.4;
    paperW_ = GetDeviceCaps(dc, PHYSICALWIDTH) / dx, paperH_ = GetDeviceCaps(dc, PHYSICALHEIGHT) / dy;
    // Where printing starts, mm from the paper's top left corner, and how far it reaches.
    areaX_ = GetDeviceCaps(dc, PHYSICALOFFSETX) / dx, areaY_ = GetDeviceCaps(dc, PHYSICALOFFSETY) / dy;
    areaW_ = GetDeviceCaps(dc, HORZRES) / dx, areaH_ = GetDeviceCaps(dc, VERTRES) / dy;
    // The calibration is measured on a sheet standing up; a page lying down is turned on the paper.
    const bool across = p.width > p.height;
    sx_ = across ? s.scaleY : s.scaleX, sy_ = across ? s.scaleX : s.scaleY;
    kx_ = dx * sx_, ky_ = dy * sy_;
    ox_ = (paperW_ - p.width * sx_) / 2 * dx - GetDeviceCaps(dc, PHYSICALOFFSETX);
    oy_ = (paperH_ - p.height * sy_) / 2 * dy - GetDeviceCaps(dc, PHYSICALOFFSETY);
    left_ = (paperW_ - p.width * sx_) / 2, top_ = (paperH_ - p.height * sy_) / 2;
  }

  // How far ink on the page lies outside what this printer can reach, mm. 0 = none.
  double lost(const layouts::Page& p) const {
    double worst = 0;
    for (auto& g : p.groups)
      for (auto& i : g.items) {
        const layouts::Rect r = seen(p, g, i);
        if (r.x1 < r.x0 || r.y1 < r.y0) continue;
        worst = std::max({worst, areaX_ - (left_ + r.x0 * sx_), left_ + r.x1 * sx_ - (areaX_ + areaW_), areaY_ - (top_ + (p.height - r.y1) * sy_),
                          top_ + (p.height - r.y0) * sy_ - (areaY_ + areaH_)});
      }
    return worst > 0.05 ? worst : 0;
  }
  bool paperSmaller(const layouts::Page& p) const { return paperW_ < p.width - 1 || paperH_ < p.height - 1; }

  void page(const layouts::Page& p) {
    SetBkMode(dc_, TRANSPARENT);
    SetPolyFillMode(dc_, ALTERNATE);
    for (std::size_t gi = 0; gi < p.groups.size(); ++gi) {
      const auto& g = p.groups[gi];
      const int kept = SaveDC(dc_);
      if (g.clip) {
        const POINT a = at({g.clip->x0, g.clip->y1}), b = at({g.clip->x1, g.clip->y0});
        IntersectClipRect(dc_, a.x, a.y, b.x, b.y);
      }
      if (g.outline.size() > 2) clip({g.outline});
      // Printers do not blend. Where ink is see-through or a picture has holes, that part of the sheet
      // is drawn again as a picture, with everything under it.
      std::size_t last = 0;
      layouts::Rect area{1e9, 1e9, -1e9, -1e9};
      for (std::size_t n = 0; n < g.items.size(); ++n) {
        const auto& i = g.items[n];
        if (i.alpha == 255 && !i.mask) continue;
        const layouts::Rect r = seen(p, g, i);
        if (r.x1 <= r.x0 || r.y1 <= r.y0) continue;
        area = {std::min(area.x0, r.x0), std::min(area.y0, r.y0), std::max(area.x1, r.x1), std::max(area.y1, r.y1)};
        last = n;
      }
      const bool blend = area.x1 > area.x0;
      for (std::size_t n = 0; n < g.items.size(); ++n) {
        item(g.items[n]);
        if (blend && n == last) blended(p, gi, last, area);
      }
      RestoreDC(dc_, kept);
    }
  }

 private:
  // Where an item can put ink, mm on the page; empty when nowhere.
  static layouts::Rect seen(const layouts::Page& p, const layouts::Group& g, const layouts::Item& i) {
    layouts::Rect r{1e9, 1e9, -1e9, -1e9};
    auto add = [&](double x, double y) { r = {std::min(r.x0, x), std::min(r.y0, y), std::max(r.x1, x), std::max(r.y1, y)}; };
    if (i.kind == layouts::Item::Image) {
      const bool turned = i.across[0] != 0 || i.across[1] != 0 || i.up[0] != 0 || i.up[1] != 0;
      const layouts::P2 u = turned ? i.across : layouts::P2{i.w, 0}, v = turned ? i.up : layouts::P2{0, i.h};
      for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b) add(i.at[0] + a * u[0] + b * v[0], i.at[1] + a * u[1] + b * v[1]);
    } else if (i.kind == layouts::Item::Text) {
      add(i.at[0], i.at[1]);
    } else {
      for (auto& path : i.paths)
        for (auto& q : path) add(q[0], q[1]);
    }
    if (g.clip) r = {std::max(r.x0, g.clip->x0), std::max(r.y0, g.clip->y0), std::min(r.x1, g.clip->x1), std::min(r.y1, g.clip->y1)};
    return {std::max(r.x0, 0.0), std::max(r.y0, 0.0), std::min(r.x1, p.width), std::min(r.y1, p.height)};
  }

  // The area of the sheet as it looks once item `last` of group `gi` is on it, as a picture.
  void blended(const layouts::Page& p, std::size_t gi, std::size_t last, const layouts::Rect& area) {
    layouts::Page part;
    part.width = p.width, part.height = p.height;
    part.groups.assign(p.groups.begin(), p.groups.begin() + std::ptrdiff_t(gi) + 1);
    part.groups.back().items.resize(last + 1);
    const double w = area.x1 - area.x0, h = area.y1 - area.y0;
    layouts::transform(part, 1, 1, -area.x0, -area.y0);
    part.width = w, part.height = h;
    const double dpi = std::min(300.0, std::sqrt(40e6 / std::max(w * h / (25.4 * 25.4), 1e-6)));   // at most 40 million dots
    auto made = layouts::picture(part, dpi);
    if (made.width <= 0 || made.height <= 0) return;
    layouts::Item im;
    im.kind = layouts::Item::Image;
    im.at = {area.x0, area.y0}, im.w = w, im.h = h, im.pxW = made.width, im.pxH = made.height;
    im.rgb = std::make_shared<const std::vector<std::uint8_t>>(std::move(made.rgb));
    image(im);
  }

  POINT at(const layouts::P2& q) const { return {LONG(std::lround(ox_ + q[0] * kx_)), LONG(std::lround(oy_ + (height_ - q[1]) * ky_))}; }
  // See-through ink on white paper is the colour mixed with white.
  static COLORREF ink(const layouts::Item& i) {
    auto mix = [&](int v) { return 255 - (255 - v) * int(i.alpha) / 255; };
    return RGB(mix(i.pen.color.r), mix(i.pen.color.g), mix(i.pen.color.b));
  }

  void clip(const std::vector<std::vector<layouts::P2>>& loops) {
    BeginPath(dc_);
    for (auto& loop : loops) {
      std::vector<POINT> pts;
      for (auto& q : loop) pts.push_back(at(q));
      if (pts.size() > 2) Polygon(dc_, pts.data(), int(pts.size()));
    }
    EndPath(dc_);
    SelectClipPath(dc_, RGN_AND);
  }

  void item(const layouts::Item& i) {
    using I = layouts::Item;
    if (i.kind == I::Stroke) stroke(i);
    else if (i.kind == I::Fill) fill(i);
    else if (i.kind == I::Text) text(i);
    else if (i.rgb && i.pxW > 0 && i.pxH > 0) image(i);
  }

  void stroke(const layouts::Item& i) {
    LOGBRUSH b{BS_SOLID, ink(i), 0};
    const DWORD w = DWORD(std::max(1L, std::lround(i.pen.width * kx_)));
    // Dashes end square so that they measure right; solid lines have round ends and corners.
    const DWORD ends = i.dashes.empty() ? PS_ENDCAP_ROUND : PS_ENDCAP_FLAT;
    Using pen(dc_, ExtCreatePen(PS_GEOMETRIC | PS_SOLID | ends | PS_JOIN_ROUND, w, &b, 0, nullptr));
    for (auto& path : i.paths) {
      if (path.size() < 2) continue;
      std::vector<Vec3> line;
      for (auto& q : path) line.push_back({q[0], q[1], 0});
      if (i.closed) line.push_back(line.front());
      const auto parts = i.dashes.empty() ? std::vector<std::vector<Vec3>>{line} : dashPath(line, layouts::dashesFor(i), 1);
      for (auto& part : parts) {
        std::vector<POINT> pts;
        for (auto& v : part) {
          const POINT p = at({v.x, v.y});
          if (pts.empty() || p.x != pts.back().x || p.y != pts.back().y) pts.push_back(p);
        }
        if (pts.size() == 1) pts.push_back({pts[0].x + 1, pts[0].y});   // a dot
        Polyline(dc_, pts.data(), int(pts.size()));
      }
    }
  }

  void fill(const layouts::Item& i) {
    std::vector<POINT> pts;
    std::vector<int> n;
    for (auto& loop : i.paths) {
      if (loop.size() < 3) continue;
      for (auto& q : loop) pts.push_back(at(q));
      n.push_back(int(loop.size()));
    }
    if (n.empty()) return;
    Using brush(dc_, CreateSolidBrush(ink(i)));
    HGDIOBJ old = SelectObject(dc_, GetStockObject(NULL_PEN));
    const int mode = SetPolyFillMode(dc_, i.nonzero ? WINDING : ALTERNATE);
    PolyPolygon(dc_, pts.data(), n.data(), int(n.size()));
    SetPolyFillMode(dc_, mode);
    SelectObject(dc_, old);
  }

  void text(const layouts::Item& i) {
    LOGFONTW f{};
    f.lfHeight = -LONG(std::lround(i.height * ky_ / 0.716));   // Arial's capitals are 0.716 of its size
    f.lfEscapement = f.lfOrientation = LONG(std::lround(i.angleDeg * 10));
    f.lfWeight = i.bold ? FW_BOLD : FW_NORMAL, f.lfCharSet = DEFAULT_CHARSET, f.lfOutPrecision = OUT_TT_PRECIS, f.lfQuality = PROOF_QUALITY;
    lstrcpynW(f.lfFaceName, L"Arial", LF_FACESIZE);
    Using font(dc_, CreateFontIndirectW(&f));
    SetTextColor(dc_, ink(i));
    SetTextAlign(dc_, TA_CENTER | TA_BASELINE);
    const std::wstring w = wide(i.text);
    const POINT p = at(i.at);
    TextOutW(dc_, p.x, p.y, w.data(), int(w.size()));
  }

  void image(const layouts::Item& i) {
    const bool turned = i.across[0] != 0 || i.across[1] != 0 || i.up[0] != 0 || i.up[1] != 0;
    const layouts::P2 u = turned ? i.across : layouts::P2{i.w, 0}, v = turned ? i.up : layouts::P2{0, i.h};
    const int kept = SaveDC(dc_);
    if (!i.paths.empty()) clip(i.paths);
    // The picture's dots, top row first, mapped onto its parallelogram on paper.
    SetGraphicsMode(dc_, GM_ADVANCED);
    const POINT tl = at({i.at[0] + v[0], i.at[1] + v[1]});
    XFORM x{};
    x.eM11 = FLOAT(u[0] * kx_ / i.pxW), x.eM12 = FLOAT(-u[1] * ky_ / i.pxW);
    x.eM21 = FLOAT(-v[0] * kx_ / i.pxH), x.eM22 = FLOAT(v[1] * ky_ / i.pxH);
    x.eDx = FLOAT(tl.x), x.eDy = FLOAT(tl.y);
    SetWorldTransform(dc_, &x);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = i.pxW, info.bmiHeader.biPlanes = 1, info.bmiHeader.biBitCount = 24;
    info.bmiHeader.biCompression = BI_RGB;
    const std::size_t row = (std::size_t(i.pxW) * 3 + 3) & ~std::size_t(3);
    SetStretchBltMode(dc_, HALFTONE);
    // In bands: drivers do not all take a whole sheet at 600 dpi at once.
    const int band = 512;
    std::vector<std::uint8_t> bgr(row * band);
    const bool masked = i.mask && i.mask->size() == std::size_t(i.pxW) * i.pxH;
    bool ok = true;
    for (int y = 0; y < i.pxH && ok; y += band) {
      const int n = std::min(band, i.pxH - y);
      for (int j = 0; j < n; ++j)
        for (int px = 0; px < i.pxW; ++px) {
          const std::size_t k = std::size_t(y + j) * i.pxW + px;
          const std::uint8_t* s = &(*i.rgb)[k * 3];
          const int solid = (masked ? (*i.mask)[k] : 255) * int(i.alpha) / 255;
          std::uint8_t* t = &bgr[std::size_t(n - 1 - j) * row + std::size_t(px) * 3];   // bottom row first
          for (int c = 0; c < 3; ++c) t[c] = std::uint8_t(255 - (255 - s[2 - c]) * solid / 255);
        }
      info.bmiHeader.biHeight = n;
      ok = StretchDIBits(dc_, 0, y, i.pxW, n, 0, 0, i.pxW, n, bgr.data(), &info, DIB_RGB_COLORS, SRCCOPY) != int(GDI_ERROR);
    }
    ModifyWorldTransform(dc_, nullptr, MWT_IDENTITY);
    RestoreDC(dc_, kept);
    if (!ok) throw std::runtime_error("the printer did not take a picture; try fewer dots per inch");
  }

  HDC dc_;
  double height_, kx_ = 1, ky_ = 1, ox_ = 0, oy_ = 0;
  double paperW_ = 0, paperH_ = 0, areaX_ = 0, areaY_ = 0, areaW_ = 0, areaH_ = 0, left_ = 0, top_ = 0, sx_ = 1, sy_ = 1;
};

}  // namespace

bool available() { return true; }

std::vector<std::string> printers() {
  DWORD need = 0, n = 0;
  const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
  EnumPrintersW(flags, nullptr, 4, nullptr, 0, &need, &n);
  std::vector<BYTE> b(need);
  std::vector<std::string> out;
  if (need && EnumPrintersW(flags, nullptr, 4, b.data(), need, &need, &n)) {
    auto* info = reinterpret_cast<PRINTER_INFO_4W*>(b.data());
    for (DWORD i = 0; i < n; ++i) out.push_back(utf8(info[i].pPrinterName));
  }
  const std::string def = utf8(defaultPrinter().c_str());
  if (auto it = std::find(out.begin(), out.end(), def); it != out.end()) std::rotate(out.begin(), it, it + 1);
  return out;
}

std::vector<Paper> papers(const std::string& printer) {
  std::vector<Paper> out;
  const std::wstring name = printer.empty() ? defaultPrinter() : wide(printer);
  if (name.empty()) return out;
  const std::wstring port = portOf(name);
  auto ask = [&](WORD what, void* to) {
    return DeviceCapabilitiesW(name.c_str(), port.c_str(), what, static_cast<LPWSTR>(to), nullptr);
  };
  const int n = int(ask(DC_PAPERS, nullptr));
  if (n <= 0) return out;
  std::vector<WORD> ids(static_cast<std::size_t>(n));
  std::vector<POINT> sizes(static_cast<std::size_t>(n));
  std::vector<wchar_t> names(static_cast<std::size_t>(n) * 64);
  if (ask(DC_PAPERS, ids.data()) != n || ask(DC_PAPERSIZE, sizes.data()) != n || ask(DC_PAPERNAMES, names.data()) != n) return out;
  for (int i = 0; i < n; ++i) {
    Paper p;
    int len = 0;
    while (len < 64 && names[std::size_t(i) * 64 + len]) ++len;
    p.name = utf8(&names[std::size_t(i) * 64], len);
    p.id = ids[std::size_t(i)];
    p.rotated = sizes[std::size_t(i)].x > sizes[std::size_t(i)].y;
    p.width = std::min(sizes[std::size_t(i)].x, sizes[std::size_t(i)].y) / 10.0;
    p.height = std::max(sizes[std::size_t(i)].x, sizes[std::size_t(i)].y) / 10.0;
    if (p.width > 0) out.push_back(p);
  }
  return out;
}

bool driverSettings(Settings& s) {
  bool cancelled = false;
  auto m = devmode(s, chosen(s), GetActiveWindow(), &cancelled);
  if (cancelled) return false;
  s.driver = std::move(m);
  return true;
}

std::string print(const std::vector<layouts::Page>& pages, const std::string& name, const Settings& s) {
  if (pages.empty()) return {};
  const std::wstring printer = chosen(s);
  const auto has = papers(utf8(printer.c_str()));
  std::vector<std::uint8_t> mode = devmode(s, printer);
  auto* m = reinterpret_cast<DEVMODEW*>(mode.data());
  m->dmCopies = short(std::clamp(s.copies, 1, 999));
  m->dmFields |= DM_COPIES | DM_COLOR;
  m->dmColor = s.color ? DMCOLOR_COLOR : DMCOLOR_MONOCHROME;
  paper(*m, pages[0], has, s.paper);
  merge(mode, printer);
  m = reinterpret_cast<DEVMODEW*>(mode.data());
  struct Dc {
    HDC h;
    ~Dc() {
      if (h) DeleteDC(h);
    }
  } dc{CreateDCW(L"WINSPOOL", printer.c_str(), nullptr, m)};
  const std::string printerName = utf8(printer.c_str());
  if (!dc.h) throw std::runtime_error(printerName + " did not answer");
  const std::wstring title = wide(name);
  DOCINFOW info{};
  info.cbSize = sizeof info, info.lpszDocName = title.c_str();
  if (StartDocW(dc.h, &info) <= 0) {
    if (GetLastError() == ERROR_CANCELLED) return {};       // "Save as" of a PDF printer was closed
    throw std::runtime_error(printerName + " did not start the job");
  }
  double lost = 0;
  bool smaller = false;
  try {
    for (std::size_t k = 0; k < pages.size(); ++k) {
      const layouts::Page& p = pages[k];
      // Later pages can be another size or turned the other way.
      if (k && (std::abs(p.width - pages[k - 1].width) > 0.5 || std::abs(p.height - pages[k - 1].height) > 0.5)) {
        paper(*m, p, has, s.paper);
        merge(mode, printer);
        m = reinterpret_cast<DEVMODEW*>(mode.data());
        if (!ResetDCW(dc.h, m)) throw std::runtime_error(printerName + " did not take the paper of page " + std::to_string(k + 1));
      }
      if (StartPage(dc.h) <= 0) throw std::runtime_error(printerName + " did not take a page");
      Painter painter(dc.h, p, s);
      lost = std::max(lost, painter.lost(p));
      smaller |= painter.paperSmaller(p);
      painter.page(p);
      if (EndPage(dc.h) <= 0) throw std::runtime_error(printerName + " did not take a page");
    }
  } catch (...) {
    AbortDoc(dc.h);
    throw;
  }
  EndDoc(dc.h);
  std::string said = "Sent " + std::to_string(pages.size()) + (pages.size() == 1 ? " page to " : " pages to ") + printerName + " at true size";
  if (smaller) said += ". The paper there is smaller than the page, so its edges are cut off";
  else if (lost > 0) {
    char b[120];
    std::snprintf(b, sizeof b, ". %.1f mm at the edge is outside what this printer reaches: choose a borderless paper or larger paper with cut marks", lost);
    said += b;
  }
  return said;
}

}  // namespace ak::app::printer

#endif
