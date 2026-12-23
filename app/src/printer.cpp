#if defined(_WIN32)
// Before everything else: other headers bring in a cut-down windows.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif

#include "printer.hpp"

#if !defined(_WIN32)

namespace ak::app::printer {
bool available() { return false; }
std::string print(const std::vector<layouts::Page>&, const std::string&) { return {}; }
}  // namespace ak::app::printer

#else

#include <akriti/plotting.hpp>

#include <algorithm>
#include <cmath>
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
std::string utf8(const wchar_t* w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(std::size_t(std::max(n, 1)), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  s.resize(s.empty() ? 0 : s.size() - 1);
  return s;
}

// The paper a page asks for: a standard size when there is one, else its measures.
void paper(DEVMODEW& m, const layouts::Page& p) {
  const double w = std::min(p.width, p.height), h = std::max(p.width, p.height);
  const struct {
    double w, h;
    short id;
  } known[] = {{210, 297, DMPAPER_A4},     {297, 420, DMPAPER_A3},      {420, 594, DMPAPER_A2},      {148, 210, DMPAPER_A5},
               {215.9, 279.4, DMPAPER_LETTER}, {215.9, 355.6, DMPAPER_LEGAL}, {279.4, 431.8, DMPAPER_TABLOID},
               {431.8, 558.8, DMPAPER_CSHEET}, {558.8, 863.6, DMPAPER_DSHEET}, {863.6, 1117.6, DMPAPER_ESHEET}};
  m.dmOrientation = p.width > p.height ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
  m.dmFields |= DM_ORIENTATION | DM_PAPERSIZE;
  m.dmFields &= ~DWORD(DM_PAPERLENGTH | DM_PAPERWIDTH | DM_FORMNAME);
  for (auto& k : known)
    if (std::abs(k.w - w) < 1 && std::abs(k.h - h) < 1) {
      m.dmPaperSize = k.id;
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

class Painter {
 public:
  Painter(HDC dc, const layouts::Page& p) : dc_(dc), height_(p.height) {
    kx_ = GetDeviceCaps(dc, LOGPIXELSX) / 25.4, ky_ = GetDeviceCaps(dc, LOGPIXELSY) / 25.4;
    ox_ = GetDeviceCaps(dc, PHYSICALOFFSETX), oy_ = GetDeviceCaps(dc, PHYSICALOFFSETY);
  }

  void page(const layouts::Page& p) {
    SetBkMode(dc_, TRANSPARENT);
    SetPolyFillMode(dc_, ALTERNATE);
    for (auto& g : p.groups) {
      const int kept = SaveDC(dc_);
      if (g.clip) {
        const POINT a = at({g.clip->x0, g.clip->y1}), b = at({g.clip->x1, g.clip->y0});
        IntersectClipRect(dc_, a.x, a.y, b.x, b.y);
      }
      for (auto& i : g.items) item(i);
      RestoreDC(dc_, kept);
    }
  }

 private:
  // mm from the lower left corner of the paper to the printer's dots, which start where it can print.
  POINT at(const layouts::P2& q) const {
    return {LONG(std::lround(q[0] * kx_)) - ox_, LONG(std::lround((height_ - q[1]) * ky_)) - oy_};
  }
  static COLORREF rgb(const Color& c) { return RGB(c.r, c.g, c.b); }

  void item(const layouts::Item& i) {
    using I = layouts::Item;
    if (i.kind == I::Stroke) stroke(i);
    else if (i.kind == I::Fill) fill(i);
    else if (i.kind == I::Text) text(i);
    else if (i.rgb && i.pxW > 0 && i.pxH > 0) image(i);
  }

  void stroke(const layouts::Item& i) {
    LOGBRUSH b{BS_SOLID, rgb(i.pen.color), 0};
    const DWORD w = DWORD(std::max(1L, std::lround(i.pen.width * kx_)));
    // Dashes end square so that they measure right; solid lines have round ends and corners.
    const DWORD ends = i.dashes.empty() ? PS_ENDCAP_ROUND : PS_ENDCAP_FLAT;
    Using pen(dc_, ExtCreatePen(PS_GEOMETRIC | PS_SOLID | ends | PS_JOIN_ROUND, w, &b, 0, nullptr));
    for (auto& path : i.paths) {
      if (path.size() < 2) continue;
      std::vector<Vec3> line;
      for (auto& q : path) line.push_back({q[0], q[1], 0});
      if (i.closed) line.push_back(line.front());
      const auto parts = i.dashes.empty() ? std::vector<std::vector<Vec3>>{line} : dashPath(line, i.dashes, 1);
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
    Using brush(dc_, CreateSolidBrush(rgb(i.pen.color)));
    HGDIOBJ old = SelectObject(dc_, GetStockObject(NULL_PEN));
    PolyPolygon(dc_, pts.data(), n.data(), int(n.size()));
    SelectObject(dc_, old);
  }

  void text(const layouts::Item& i) {
    LOGFONTW f{};
    f.lfHeight = -LONG(std::lround(i.height * ky_ / 0.716));   // Arial's capitals are 0.716 of its size
    f.lfEscapement = f.lfOrientation = LONG(std::lround(i.angleDeg * 10));
    f.lfWeight = FW_NORMAL, f.lfCharSet = DEFAULT_CHARSET, f.lfOutPrecision = OUT_TT_PRECIS, f.lfQuality = PROOF_QUALITY;
    lstrcpynW(f.lfFaceName, L"Arial", LF_FACESIZE);
    Using font(dc_, CreateFontIndirectW(&f));
    SetTextColor(dc_, rgb(i.pen.color));
    SetTextAlign(dc_, TA_CENTER | TA_BASELINE);
    const std::wstring w = wide(i.text);
    const POINT p = at(i.at);
    TextOutW(dc_, p.x, p.y, w.data(), int(w.size()));
  }

  void image(const layouts::Item& i) {
    const POINT a = at({i.at[0], i.at[1] + i.h}), b = at({i.at[0] + i.w, i.at[1]});
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = i.pxW, info.bmiHeader.biPlanes = 1, info.bmiHeader.biBitCount = 24;
    info.bmiHeader.biCompression = BI_RGB;
    const std::size_t row = (std::size_t(i.pxW) * 3 + 3) & ~std::size_t(3);
    SetStretchBltMode(dc_, HALFTONE);
    // In bands: drivers do not all take a whole sheet at 600 dpi at once.
    const int band = 512;
    std::vector<std::uint8_t> bgr(row * band);
    for (int y = 0; y < i.pxH; y += band) {
      const int n = std::min(band, i.pxH - y);
      for (int j = 0; j < n; ++j)
        for (int x = 0; x < i.pxW; ++x) {
          const std::uint8_t* s = &(*i.rgb)[(std::size_t(y + j) * i.pxW + x) * 3];
          std::uint8_t* t = &bgr[std::size_t(n - 1 - j) * row + std::size_t(x) * 3];   // bottom row first
          t[0] = s[2], t[1] = s[1], t[2] = s[0];
        }
      const int y0 = a.y + int(std::lround(double(b.y - a.y) * y / i.pxH)), y1 = a.y + int(std::lround(double(b.y - a.y) * (y + n) / i.pxH));
      info.bmiHeader.biHeight = n;
      if (StretchDIBits(dc_, a.x, y0, b.x - a.x, y1 - y0, 0, 0, i.pxW, n, bgr.data(), &info, DIB_RGB_COLORS, SRCCOPY) == int(GDI_ERROR))
        throw std::runtime_error("the printer did not take a picture; try fewer dots per inch");
    }
  }

  HDC dc_;
  double height_, kx_ = 1, ky_ = 1;
  LONG ox_ = 0, oy_ = 0;
};

struct Freed {
  void operator()(void* h) const { GlobalFree(h); }
};
using Global = std::unique_ptr<void, Freed>;

}  // namespace

bool available() { return true; }

std::string print(const std::vector<layouts::Page>& pages, const std::string& name) {
  if (pages.empty()) return {};
  PRINTDLGW d{};
  d.lStructSize = sizeof d;
  d.hwndOwner = GetActiveWindow();
  // The default printer's settings, with our paper, are what the window opens on.
  d.Flags = PD_RETURNDEFAULT;
  if (!PrintDlgW(&d)) throw std::runtime_error("Windows has no printer set up");
  if (d.hDevMode)
    if (auto* m = static_cast<DEVMODEW*>(GlobalLock(d.hDevMode))) {
      paper(*m, pages[0]);
      GlobalUnlock(d.hDevMode);
    }
  d.Flags = PD_RETURNDC | PD_USEDEVMODECOPIESANDCOLLATE | PD_NOPAGENUMS | PD_NOSELECTION | PD_ALLPAGES;
  d.nCopies = 1;
  const BOOL ok = PrintDlgW(&d);
  Global mode(d.hDevMode), names(d.hDevNames);
  if (!ok) {
    if (const DWORD e = CommDlgExtendedError()) throw std::runtime_error("the print window failed (" + std::to_string(e) + ")");
    return {};
  }
  struct Dc {
    HDC h;
    ~Dc() {
      if (h) DeleteDC(h);
    }
  } dc{d.hDC};
  if (!dc.h) throw std::runtime_error("the printer did not answer");
  std::string printerName = "the printer";
  if (names)
    if (auto* n = static_cast<DEVNAMES*>(GlobalLock(names.get()))) {
      printerName = utf8(reinterpret_cast<wchar_t*>(n) + n->wDeviceOffset);
      GlobalUnlock(names.get());
    }
  const std::wstring title = wide(name);
  DOCINFOW info{};
  info.cbSize = sizeof info, info.lpszDocName = title.c_str();
  if (StartDocW(dc.h, &info) <= 0) {
    if (GetLastError() == ERROR_CANCELLED) return {};       // "Save as" of a PDF printer was closed
    throw std::runtime_error(printerName + " did not start the job");
  }
  bool tooSmall = false;
  try {
    for (std::size_t k = 0; k < pages.size(); ++k) {
      const layouts::Page& p = pages[k];
      // Later pages can be another size or turned the other way. What was chosen in the window stays for the first size.
      if (k && mode && (std::abs(p.width - pages[k - 1].width) > 0.5 || std::abs(p.height - pages[k - 1].height) > 0.5))
        if (auto* m = static_cast<DEVMODEW*>(GlobalLock(mode.get()))) {
          paper(*m, p);
          ResetDCW(dc.h, m);
          GlobalUnlock(mode.get());
        }
      if (StartPage(dc.h) <= 0) throw std::runtime_error(printerName + " did not take a page");
      const double w = GetDeviceCaps(dc.h, PHYSICALWIDTH) * 25.4 / GetDeviceCaps(dc.h, LOGPIXELSX);
      const double h = GetDeviceCaps(dc.h, PHYSICALHEIGHT) * 25.4 / GetDeviceCaps(dc.h, LOGPIXELSY);
      tooSmall |= w < p.width - 2 || h < p.height - 2;
      Painter(dc.h, p).page(p);
      if (EndPage(dc.h) <= 0) throw std::runtime_error(printerName + " did not take a page");
    }
  } catch (...) {
    AbortDoc(dc.h);
    throw;
  }
  EndDoc(dc.h);
  return "Sent " + std::to_string(pages.size()) + (pages.size() == 1 ? " page to " : " pages to ") + printerName + " at true size" +
         (tooSmall ? ". The paper there is smaller than the page, so its edges are cut off" : "");
}

}  // namespace ak::app::printer

#endif
