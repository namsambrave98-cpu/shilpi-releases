// Pictures of the 2D drawing and of pages to print, drawn without a graphics card, so
// that they work on the command line and on any screen of the app.
#include <akriti/ai/toolbox.hpp>
#include <akriti/draft/display.hpp>
#include <akriti/layouts.hpp>
#include <akriti/tessellate.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>

#include "toolbox_impl.hpp"

namespace ak::ai {

using namespace detail;
using draft::Box2;
using draft::P2;

namespace {

struct Ink {
  std::uint8_t r = 0, g = 0, b = 0, a = 255;
};
Ink inkOf(std::uint32_t abgr) { return {std::uint8_t(abgr), std::uint8_t(abgr >> 8), std::uint8_t(abgr >> 16), std::uint8_t(abgr >> 24)}; }

// Drawn three times as fine as shown, then averaged: smooth lines without any library.
class Canvas {
 public:
  static constexpr int kFine = 3;
  Canvas(int w, int h) : w_(w * kFine), h_(h * kFine), px_(std::size_t(w_) * std::size_t(h_) * 3, 255) { wide(); }

  // Everything below is in picture pixels, y down.
  void clip(double x0, double y0, double x1, double y1) {
    cx0_ = std::clamp(int(std::floor(x0 * kFine)), 0, w_), cx1_ = std::clamp(int(std::ceil(x1 * kFine)), 0, w_);
    cy0_ = std::clamp(int(std::floor(y0 * kFine)), 0, h_), cy1_ = std::clamp(int(std::ceil(y1 * kFine)), 0, h_);
  }
  void wide() { cx0_ = cy0_ = 0, cx1_ = w_, cy1_ = h_; }

  void fill(const P2* p, std::size_t n, Ink c) {
    double lo = 1e300, hi = -1e300;
    for (std::size_t i = 0; i < n; ++i) {
      if (!std::isfinite(p[i].x) || !std::isfinite(p[i].y)) return;
      lo = std::min(lo, p[i].y * kFine), hi = std::max(hi, p[i].y * kFine);
    }
    const int y0 = std::max<int>(cy0_, int(std::max(lo - 1, -1.0))), y1 = std::min<int>(cy1_ - 1, int(std::min(hi + 1, double(h_))));
    for (int y = y0; y <= y1; ++y) {
      const double at = y + 0.5;
      xs_.clear();
      for (std::size_t i = 0; i < n; ++i) {
        const P2 a = p[i] * double(kFine), b = p[(i + 1) % n] * double(kFine);
        if ((a.y <= at) == (b.y <= at)) continue;
        xs_.push_back(a.x + (b.x - a.x) * (at - a.y) / (b.y - a.y));
      }
      std::sort(xs_.begin(), xs_.end());
      for (std::size_t i = 0; i + 1 < xs_.size(); i += 2) {
        const int a = int(std::ceil(std::max(xs_[i] - 0.5, double(cx0_)))), b = int(std::floor(std::min(xs_[i + 1] - 0.5, double(cx1_ - 1))));
        for (int x = a; x <= b; ++x) dot(x, y, c);
      }
    }
  }
  void line(P2 a, P2 b, double width, Ink c) {
    width = std::max(width, 0.9);
    P2 d = b - a;
    const double l = std::hypot(d.x, d.y);
    d = l > 1e-9 ? d / l : P2{1, 0};
    const P2 e = d * (width / 2), s{-e.y, e.x};
    const P2 q[] = {a - e + s, b + e + s, b + e - s, a - e - s};
    fill(q, 4, c);
  }
  void picture(P2 corner, P2 across, P2 up, const std::uint8_t* px, int w, int h, int channels) {
    const double det = across.x * up.y - across.y * up.x;
    if (std::abs(det) < 1e-9 || w < 1 || h < 1) return;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (P2 q : {corner, corner + across, corner + up, corner + across + up}) x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
    for (int y = std::max(cy0_, int(std::max(0.0, y0 * kFine))); y < std::min(cy1_, int(std::min<double>(h_, y1 * kFine + 1))); ++y)
      for (int x = std::max(cx0_, int(std::max(0.0, x0 * kFine))); x < std::min(cx1_, int(std::min<double>(w_, x1 * kFine + 1))); ++x) {
        const P2 d = P2{(x + 0.5) / kFine, (y + 0.5) / kFine} - corner;
        const double u = (d.x * up.y - d.y * up.x) / det, v = (across.x * d.y - across.y * d.x) / det;
        if (u < 0 || v < 0 || u >= 1 || v >= 1) continue;
        const std::uint8_t* s = px + (std::size_t(std::min(h - 1, int((1 - v) * h))) * std::size_t(w) + std::size_t(u * w)) * std::size_t(channels);
        dot(x, y, {s[0], s[1], s[2], channels == 4 ? s[3] : std::uint8_t(255)});
      }
  }
  std::vector<std::uint8_t> png() const {
    draft::Bitmap b;
    b.w = w_ / kFine, b.h = h_ / kFine;
    b.rgba.resize(std::size_t(b.w) * std::size_t(b.h) * 4, 255);
    for (int y = 0; y < b.h; ++y)
      for (int x = 0; x < b.w; ++x)
        for (int k = 0; k < 3; ++k) {
          int sum = 0;
          for (int j = 0; j < kFine; ++j)
            for (int i = 0; i < kFine; ++i) sum += px_[(std::size_t(y * kFine + j) * std::size_t(w_) + std::size_t(x * kFine + i)) * 3 + std::size_t(k)];
          b.rgba[(std::size_t(y) * std::size_t(b.w) + std::size_t(x)) * 4 + std::size_t(k)] = std::uint8_t(sum / (kFine * kFine));
        }
    const std::string s = draft::pngBytes(b);
    return {s.begin(), s.end()};
  }

 private:
  void dot(int x, int y, Ink c) {
    std::uint8_t* q = &px_[(std::size_t(y) * std::size_t(w_) + std::size_t(x)) * 3];
    if (c.a == 255) q[0] = c.r, q[1] = c.g, q[2] = c.b;
    else
      for (int k = 0; k < 3; ++k) q[k] = std::uint8_t((q[k] * (255 - c.a) + (k == 0 ? c.r : k == 1 ? c.g : c.b) * c.a) / 255);
  }
  int w_, h_, cx0_ = 0, cy0_ = 0, cx1_ = 0, cy1_ = 0;
  std::vector<std::uint8_t> px_;
  std::vector<double> xs_;
};

// Puts one space of the drawing on the canvas. `k`: picture pixels for one unit; the drawing point `from` comes to `to`.
void space(Canvas& c, const draft::MemDb& db, const std::string& name, P2 from, P2 to, double k, double turnRad, const Box2& seen, const std::vector<std::string>& frozen,
           bool paper, double pixelsPerMm, const std::string& folder) {
  draft::DisplayOptions o;
  o.background = 0xFFFFFF;
  o.pixel = 1 / k;
  o.origin = from;
  o.clip = seen;
  o.frozen = frozen;
  o.folder = folder;
  o.plotting = paper;
  o.lineweights = paper;
  o.pixelsPerMm = pixelsPerMm;
  const double co = std::cos(turnRad), si = std::sin(turnRad);
  auto dir = [&](P2 p) { return P2{(p.x * co - p.y * si) * k, -(p.x * si + p.y * co) * k}; };
  std::vector<draft::Piece> ps;
  std::vector<draft::Picture> pics;
  for (draft::Id i : db.orderOf(name)) {
    const draft::Entity& e = *db.get(i);
    const auto* l = db.tables().layer(e.props.layer);
    if ((l && (!l->on || l->frozen || (paper && !l->plot))) || db.hidden.count(i) || !db.box(i).overlaps(seen)) continue;
    ps.clear();
    pics.clear();
    draft::display(e, db.tables(), o, ps, &pics);
    for (auto& q : pics)
      if (auto b = draft::loadBitmap(draft::findFile(q.file, folder))) c.picture(to + dir(q.corner), dir(q.across), dir(q.up), b->rgba.data(), b->w, b->h, 4);
    for (auto& p : ps) {
      const P2 q[] = {to + dir({p.x0, p.y0}), to + dir({p.x1, p.y1}), to + dir({p.x2, p.y2}), to + dir({p.x3, p.y3})};
      if (p.width > 0) c.line(q[0], q[1], paper ? p.width : 1, inkOf(p.rgba));
      else c.fill(q, 4, inkOf(p.rgba));
    }
  }
}

// `h`: whose drawing it is, for what only the 3D model holds and for pictures beside the file; none for a drawing on its own.
std::vector<std::uint8_t> drawing(draft::MemDb* m, Host* h, const PictureRequest& q) {
  if (!m) throw ToolError("There is no 2D drawing here");
  Box2 b;
  for (auto id : q.drawn) {
    if (!m->get(id)) throw ToolError("There is no d" + std::to_string(id));
    b.add(m->box(id));
  }
  const std::string sp = m->space;
  std::vector<std::pair<P2, P2>> above;   // what only the model holds, from above
  const double mm = onefile::mmPerUnit(*m);
  if (h && sp.empty() && h->links())
    for (ObjectId id : onefile::modelOnly(h->doc(), *h->links())) {
      const auto o = h->doc().get(id);
      if (!o || !h->doc().isVisible(*o) || o->shape.IsNull() || above.size() > 200000) continue;
      try {
        const DisplayMesh t = tessellate(o->shape);
        for (std::size_t i = 0; i + 5 < t.edgePoints.size(); i += 6)
          above.push_back({P2{(t.origin.x + t.edgePoints[i]) / mm, (t.origin.y + t.edgePoints[i + 1]) / mm}, P2{(t.origin.x + t.edgePoints[i + 3]) / mm, (t.origin.y + t.edgePoints[i + 4]) / mm}});
      } catch (...) {
      }
    }
  if (q.window.size() == 4) b = {}, b.add(P2{q.window[0], q.window[1]}), b.add(P2{q.window[2], q.window[3]});
  else if (q.drawn.empty()) {
    for (auto id : m->orderOf(sp)) if (m->visible(id)) b.add(m->box(id));
    for (auto& [p, r] : above) b.add(p), b.add(r);
  }
  if (!b.valid()) throw ToolError("The 2D drawing is empty");
  P2 size = b.hi - b.lo;
  const double least = std::max({size.x, size.y, 1e-6}) * 1e-3;
  const double k = std::min(q.width * 0.94 / std::max(size.x, least), q.height * 0.94 / std::max(size.y, least));
  const P2 mid = b.center(), half{q.width / k / 2, q.height / k / 2};
  Canvas c(q.width, q.height);
  const P2 to{q.width / 2.0, q.height / 2.0};
  for (auto& [p, r] : above) {
    const P2 a = (p - mid) * k, e = (r - mid) * k;
    c.line({to.x + a.x, to.y - a.y}, {to.x + e.x, to.y - e.y}, 1, {165, 170, 178, 255});
  }
  if (!sp.empty())
    for (auto id : m->orderOf(sp)) {
      const auto& e = *m->get(id);
      if (e.type != draft::EType::Viewport || e.v.size() < 2 || !(e.patternScale > 0) || !m->visible(id)) continue;
      const P2 at = (e.p() - mid) * k, hs{e.sx / 2 * k, e.sy / 2 * k};
      const P2 px{to.x + at.x, to.y - at.y};
      c.clip(px.x - hs.x, px.y - hs.y, px.x + hs.x, px.y + hs.y);
      const double reach = std::hypot(e.sx, e.sy) / 2 / e.patternScale;
      space(c, *m, "", e.p(1), px, k * e.patternScale, e.rotation, {e.p(1) - P2{reach, reach}, e.p(1) + P2{reach, reach}}, draft::frozenIn(e), false, 3.8, {});
      c.wide();
    }
  const std::string folder = h ? std::filesystem::path(h->drawingPath()).parent_path().string() : std::string();
  space(c, *m, sp, mid, to, k, 0, {mid - half, mid + half}, {}, false, 3.8, folder);
  return c.png();
}

// A layout of the 2D drawing on its paper.
std::vector<std::uint8_t> drawingPage(Host& h, const draft::LayoutDef& l, const PictureRequest& q) {
  auto* m = h.drawing();
  const double unit = l.unit > 0 ? l.unit : 1, k = q.width / l.width;   // pixels per mm
  Canvas c(q.width, std::clamp(int(std::lround(l.height * k)), 50, 3000));
  const double H = l.height * k;
  const P2 corner{l.ox, l.oy};
  const std::string folder = std::filesystem::path(h.drawingPath()).parent_path().string();
  for (auto id : m->orderOf(l.name)) {
    const auto& e = *m->get(id);
    if (e.type != draft::EType::Viewport || e.v.size() < 2 || !(e.patternScale > 0) || !m->visible(id)) continue;
    const P2 at = (e.p() - corner) * (unit * k), hs{e.sx / 2 * unit * k, e.sy / 2 * unit * k}, px{at.x, H - at.y};
    c.clip(px.x - hs.x, px.y - hs.y, px.x + hs.x, px.y + hs.y);
    const double reach = std::hypot(e.sx, e.sy) / 2 / e.patternScale;
    space(c, *m, "", e.p(1), px, k * unit * e.patternScale, e.rotation, {e.p(1) - P2{reach, reach}, e.p(1) + P2{reach, reach}}, draft::frozenIn(e), true, k, folder);
    c.wide();
  }
  space(c, *m, l.name, corner, {0, H}, unit * k, 0, {corner, corner + P2{l.width, l.height} / unit}, {}, true, k, folder);
  return c.png();
}

std::vector<std::uint8_t> modelPage(const Document& d, const layouts::Page& p, const PictureRequest& q) {
  const double k = q.width / p.width;
  Canvas c(q.width, std::clamp(int(std::lround(p.height * k)), 50, 3000));
  const double H = p.height * k;
  auto at = [&](double x, double y) { return P2{x * k, H - y * k}; };
  const draft::Font& font = draft::fontNamed("Arial");
  for (auto& g : p.groups) {
    if (g.clip) c.clip(g.clip->x0 * k, H - g.clip->y1 * k, g.clip->x1 * k, H - g.clip->y0 * k);
    for (auto& it : g.items) {
      const Ink ink{std::uint8_t(it.pen.color.r), std::uint8_t(it.pen.color.g), std::uint8_t(it.pen.color.b), 255};
      if (it.kind == layouts::Item::Stroke) {
        for (auto& path : it.paths) {
          std::vector<P2> line;
          for (auto& v : path) line.push_back({v[0], v[1]});
          if (it.closed && line.size() > 2) line.push_back(line.front());
          auto piece = [&](P2 a, P2 b) { c.line(at(a.x, a.y), at(b.x, b.y), it.pen.width * k, ink); };
          if (!it.dashes.empty()) draft::dashed(line, it.dashes, 1, 0.5 / k, piece);
          else for (std::size_t i = 0; i + 1 < line.size(); ++i) piece(line[i], line[i + 1]);
        }
      } else if (it.kind == layouts::Item::Fill) {
        std::vector<std::vector<P2>> loops;
        for (auto& path : it.paths) {
          loops.emplace_back();
          for (auto& v : path) loops.back().push_back(at(v[0], v[1]));
        }
        for (auto& f : draft::fillPieces(loops, false)) c.fill(f.data(), 4, ink);
      } else if (it.kind == layouts::Item::Text) {
        const auto s = draft::decode(it.text);
        double w = 0;
        for (auto ch : s) w += font.advance(ch);
        const double t = it.angleDeg * 3.14159265358979323846 / 180, co = std::cos(t), si = std::sin(t);
        double x = -w / 2;
        auto put = [&](P2 v) { v = (v + P2{x, 0}) * it.height; return at(it.at[0] + v.x * co - v.y * si, it.at[1] + v.x * si + v.y * co); };
        for (auto ch : s) {
          if (font.stroke()) {
            for (auto& l : font.strokes(ch, 1)) for (std::size_t i = 0; i + 1 < l.size(); ++i) c.line(put(l[i]), put(l[i + 1]), it.height * k / 9, ink);
          } else
            for (auto& f : font.fill(ch, 1)) {
              const P2 v[] = {put(f[0]), put(f[1]), put(f[2]), put(f[3])};
              c.fill(v, 4, ink);
            }
          x += font.advance(ch);
        }
      } else if (it.rgb && it.rgb->size() >= std::size_t(it.pxW) * std::size_t(it.pxH) * 3)
        c.picture(at(it.at[0], it.at[1]), {it.w * k, 0}, {0, -it.h * k}, it.rgb->data(), it.pxW, it.pxH, 3);
    }
    c.wide();
  }
  (void)d;
  return c.png();
}

}  // namespace

std::vector<std::uint8_t> drawingPicture(draft::MemDb& db, const PictureRequest& q) { return drawing(&db, nullptr, q); }

std::vector<std::uint8_t> flatPicture(Host& h, const PictureRequest& q) {
  if (q.view == "draft") return drawing(h.drawing(), &h, q);
  const std::string name = q.view.substr(5);
  if (const auto* l = layouts::byName(h.doc(), name)) {
    layouts::PrintOptions o;
    o.dpi = std::clamp(q.width / (l->width / 25.4), 40.0, 200.0);
    return modelPage(h.doc(), layouts::draw(h.doc(), l->id, o), q);
  }
  std::string all;
  for (auto& l : h.doc().state().layouts) all += (all.empty() ? "" : ", ") + plainText(l.name, 60);
  if (auto* m = h.drawing())
    for (auto& l : m->tables().layouts) {
      if (draft::sameName(l.name, name)) return drawingPage(h, l, q);
      all += (all.empty() ? "" : ", ") + plainText(l.name, 60);
    }
  throw ToolError("There is no page called " + plainText(name, 60) + ". Pages: " + (all.empty() ? "none" : all));
}

void writeLabels(std::vector<std::uint8_t>& rgba, int w, int h, const std::vector<std::pair<std::array<double, 2>, std::string>>& labels) {
  if (labels.empty() || w < 1 || h < 1 || rgba.size() < std::size_t(w) * std::size_t(h) * 4) return;
  auto rgb = std::make_shared<std::vector<std::uint8_t>>(std::size_t(w) * std::size_t(h) * 3);
  for (std::size_t i = 0; i < std::size_t(w) * std::size_t(h); ++i)
    for (std::size_t k = 0; k < 3; ++k) (*rgb)[i * 3 + k] = rgba[i * 4 + k];
  // One millimetre of this page is one pixel of the picture; y goes up on a page.
  layouts::Page page;
  page.width = w, page.height = h;
  layouts::Group g;
  layouts::Item image;
  image.kind = layouts::Item::Image;
  image.w = w, image.h = h, image.rgb = rgb, image.pxW = w, image.pxH = h;
  g.items.push_back(image);
  constexpr double kCap = 9;
  std::vector<std::array<double, 3>> placed;   // x, y, half width
  for (const auto& [at, text] : labels) {
    const double x = at[0];
    double y = h - at[1];
    if (!(x >= 0 && x <= w && y >= 0 && y <= h)) continue;
    const double half = double(text.size()) * kCap * 0.45 + 3;
    // One that would cover another moves down or up, clear of it.
    for (const double step : {0.0, -17.0, 17.0, -34.0, 34.0}) {
      const double to = y + step;
      const bool clear = std::none_of(placed.begin(), placed.end(),
                                      [&](const auto& q) { return std::abs(q[0] - x) < q[2] + half && std::abs(q[1] - to) < kCap + 6; });
      if (clear) {
        y = to;
        break;
      }
    }
    placed.push_back({x, y, half});
    layouts::Item box;
    box.kind = layouts::Item::Fill;
    box.pen.color = Color{255, 255, 255};
    box.paths = {{{x - half, y - 3}, {x + half, y - 3}, {x + half, y + kCap + 3}, {x - half, y + kCap + 3}}};
    g.items.push_back(box);
    layouts::Item words;
    words.kind = layouts::Item::Text;
    words.pen.color = Color{20, 20, 20};
    words.text = text, words.at = {x, y}, words.height = kCap;
    g.items.push_back(words);
  }
  page.groups.push_back(std::move(g));
  const layouts::Picture p = layouts::picture(page, 25.4);
  if (p.width != w || p.height != h) return;
  for (std::size_t i = 0; i < std::size_t(w) * std::size_t(h); ++i)
    for (std::size_t k = 0; k < 3; ++k) rgba[i * 4 + k] = p.rgb[i * 3 + k];
}

}  // namespace ak::ai
