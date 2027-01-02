#include <akriti/steel/drawing.hpp>

#include "drawing_sheet.hpp"
#include "drawing_view.hpp"

#include <akriti/parts/light.hpp>
#include <akriti/sheets.hpp>
#include <akriti/steel/assembly.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/report.hpp>
#include <akriti/steel/steel.hpp>
#include <akriti/geometry.hpp>
#include <akriti/work.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::steel {
namespace {

// Marks and assemblies are worked out over the whole model. While a set of drawings is written the model
// stands still, so they are worked once for the set and not once for every drawing.
struct Known {
  const Document* doc = nullptr;
  std::optional<std::map<ObjectId, Marks>> marks;
  std::optional<std::vector<Assembly>> groups;
};
thread_local Known* known = nullptr;

struct Keep {
  Known here;
  Known* before = known;
  explicit Keep(const Document& doc) { here.doc = &doc, known = &here; }
  ~Keep() { known = before; }
  Keep(const Keep&) = delete;
};

std::map<ObjectId, Marks> marksOf(const Document& doc) {
  if (!known || known->doc != &doc) return marks(doc);
  if (!known->marks) known->marks = marks(doc);
  return *known->marks;
}

std::vector<Assembly> assembliesOf(const Document& doc) {
  if (!known || known->doc != &doc) return assemblies(doc);
  if (!known->groups) known->groups = assemblies(doc);
  return *known->groups;
}

using sheet::Panel;
using sheet::Point;

std::string fix(double v, int places) {
  char b[32];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  return b;
}
std::string whole(double v) { return fix(v, std::fabs(v - std::round(v)) < 0.05 ? 0 : 1); }

// ---- what is drawn -----------------------------------------------------------------------------

struct Bore {                 // a hole in model coordinates
  Vec3 at, dir;
  double d = 0, slot = 0;
};

struct Piece {
  ObjectId id = kNoObject;
  std::vector<std::array<Vec3, 3>> tris;
  std::vector<Bore> holes;
  std::vector<Vec3> corners;   // corners of notches and cuts, in the model
};

Piece pieceOf(const Document& doc, ObjectId id) {
  Piece out;
  out.id = id;
  const Entity& e = *entityOf(doc, id);
  auto take = [&](const Mesh& m, const auto& place) {
    for (const auto& f : m.f) {
      const Vec3 a = place(m.v[std::size_t(f.a)]), b = place(m.v[std::size_t(f.b)]), c = place(m.v[std::size_t(f.c)]);
      out.tris.push_back({a, b, c});
      if (f.d >= 0 && f.d != f.c) out.tris.push_back({a, c, place(m.v[std::size_t(f.d)])});
    }
  };
  if (e.as<PartData>()) {
    for (const Placed& one : placedParts(e)) {
      take(parts::lightMesh(one.part, 32), [&](const Vec3& p) { return one.frame.point(p); });
      for (const parts::Hole& h : one.part.holes) {
        // Where the hole is on the piece: the middle of the drilled stretch nearest the part.
        const Vec3 at = one.frame.point(h.at), dir = one.frame.direction(h.dir);
        out.holes.push_back({at, dir, h.diameter, h.slotLength});
      }
      for (const parts::Cut& c : one.part.cuts)
        if (c.kind == parts::Cut::Prism)
          for (const Vec3& p : c.outline) out.corners.push_back(one.frame.point(p));
    }
  } else if (e.as<BoltData>() || e.as<WeldData>()) {
    const TopoDS_Shape s = displayShape(e, 12);
    if (!s.IsNull()) take(*mesh::of(s), [](const Vec3& p) { return p; });
  }
  return out;
}

struct Camera3 {
  view::Camera cam;
  const char* name;
};
view::Camera camera(const Vec3& right, const Vec3& up) { return {right.normalized(), up.normalized()}; }

// Stretches left out of a long piece, so that it fits the sheet.
struct Breaks {
  std::vector<std::pair<double, double>> cut;   // model x
  double gap = 0;                               // what each leaves, model mm
  double map(double x) const {
    double off = 0;
    for (auto [a, b] : cut) {
      if (x >= b) off += (b - a) - gap;
      else if (x > a) return a - off + (x - a) / (b - a) * gap;
    }
    return x - off;
  }
};

Breaks breaksFor(std::vector<double> features, double lo, double hi, double scale) {
  Breaks out;
  features.push_back(lo);
  features.push_back(hi);
  std::sort(features.begin(), features.end());
  const double keep = 25 * scale;   // paper mm kept either side of a feature
  out.gap = 6 * scale;
  for (std::size_t i = 0; i + 1 < features.size(); ++i) {
    const double a = features[i] + keep, b = features[i + 1] - keep;
    if (b - a > 30 * scale) out.cut.push_back({a, b});
  }
  return out;
}

// One view on paper: lines, holes' centre marks and breaks. `ox, oy` is the model point at paper 0, 0.
struct View {
  Panel panel;
  view::Drawn drawn;
  view::Camera cam;
  Breaks breaks;
  double scale = 1, ox = 0, oy = 0;
  Point paper(const view::Flat& f) const { return {(breaks.map(f.x) - ox) / scale, (f.y - oy) / scale}; }
  Point of(const Vec3& p) const { return paper(cam.flat(p)); }
};

View makeView(const std::vector<Piece>& pieces, const view::Camera& cam, double scale, bool hidden, const Breaks& breaks = {},
              const std::optional<view::Zone>& zone = std::nullopt) {
  View v;
  v.cam = cam;
  v.scale = scale;
  v.breaks = breaks;
  std::vector<view::Solid> solids;
  for (const Piece& p : pieces) solids.push_back({p.tris, int(solids.size())});
  v.drawn = view::draw(solids, cam, hidden, zone);
  if (v.drawn.empty()) return v;
  v.ox = breaks.map(v.drawn.lo.x), v.oy = v.drawn.lo.y;
  auto add = [&](const view::Line& l, int layer) {
    // A line through a break is drawn in the pieces that stay.
    std::vector<double> at{l.a.x, l.b.x};
    for (auto [a, b] : breaks.cut)
      for (double e : {a, b})
        if (e > std::min(l.a.x, l.b.x) && e < std::max(l.a.x, l.b.x)) at.push_back(e);
    std::sort(at.begin(), at.end());
    auto yAt = [&](double x) { return std::fabs(l.b.x - l.a.x) < 1e-9 ? 0 : l.a.y + (l.b.y - l.a.y) * (x - l.a.x) / (l.b.x - l.a.x); };
    auto inBreak = [&](double x) {
      for (auto [a, b] : breaks.cut)
        if (x > a + 1e-6 && x < b - 1e-6) return true;
      return false;
    };
    if (std::fabs(l.b.x - l.a.x) < 1e-6) {
      if (!inBreak(l.a.x)) v.panel.line(v.paper(l.a), v.paper(l.b), layer);
      return;
    }
    for (std::size_t i = 0; i + 1 < at.size(); ++i)
      if (at[i + 1] - at[i] > 1e-6 && !inBreak((at[i] + at[i + 1]) / 2))
        v.panel.line(v.paper({at[i], yAt(at[i])}), v.paper({at[i + 1], yAt(at[i + 1])}), layer);
  };
  for (const auto& l : v.drawn.seen) add(l, sheet::kSeen);
  for (const auto& l : v.drawn.hidden) add(l, sheet::kHidden);
  for (const auto& l : v.drawn.cut) v.panel.line(v.paper(l.a), v.paper(l.b), sheet::kAxis);
  // Break marks.
  const double h = (v.drawn.hi.y - v.drawn.lo.y) / scale;
  for (auto [a, b] : breaks.cut)
    for (double e : {a, b}) {
      const double x = (breaks.map(e) - v.ox) / scale;
      v.panel.poly({{x, -2}, {x, h / 2 - 1.5}, {x - 1.2, h / 2 - 0.5}, {x + 1.2, h / 2 + 0.5}, {x, h / 2 + 1.5}, {x, h + 2}}, sheet::kDim);
    }
  // Centre marks on holes looked straight into.
  const Vec3 n = cam.towards();
  std::set<std::pair<long long, long long>> marked;
  for (const Piece& p : pieces)
    for (const Bore& b : p.holes) {
      if (std::fabs(b.dir.dot(n)) < 0.95) continue;
      if (zone) {
        const Vec3 l = zone->frame.localPoint(b.at);
        if (l.x < zone->lo.x || l.x > zone->hi.x || l.y < zone->lo.y || l.y > zone->hi.y) continue;
      }
      const Point c = v.of(b.at);
      if (!marked.insert({std::llround(c.x * 10), std::llround(c.y * 10)}).second) continue;
      const double r = std::max(b.d / scale / 2 + 1, 1.5);
      v.panel.line({c.x - r, c.y}, {c.x + r, c.y}, sheet::kAxis);
      v.panel.line({c.x, c.y - r}, {c.x, c.y + r}, sheet::kAxis);
    }
  return v;
}

// Sorted places with near-equal ones merged.
std::vector<double> places(std::vector<double> v) {
  std::sort(v.begin(), v.end());
  std::vector<double> out;
  for (double x : v)
    if (out.empty() || x - out.back() > 0.6) out.push_back(x);
  return out;
}

// Dimensions of one piece seen in a view: along below (holes and notches from the start), across at the left.
// `alongOnly`: just the running line along x.
void dimension(View& v, const Piece& p, bool across, bool overall = true) {
  const view::Drawn& d = v.drawn;
  if (d.empty()) return;
  const Vec3 n = v.cam.towards();
  std::vector<double> xs, ys;
  std::map<std::pair<long long, long long>, int> groups;   // diameter and slot -> count
  std::map<std::pair<long long, long long>, Point> sample;
  for (const Bore& b : p.holes) {
    if (std::fabs(b.dir.dot(n)) < 0.95) continue;
    const view::Flat f = v.cam.flat(b.at);
    xs.push_back(f.x), ys.push_back(f.y);
    const std::pair<long long, long long> key{std::llround(b.d * 10), std::llround(b.slot * 10)};
    ++groups[key];
    if (!sample.count(key) || v.paper(f).x < sample[key].x) sample[key] = v.paper(f);
  }
  for (const Vec3& c : p.corners) {
    const view::Flat f = v.cam.flat(c);
    if (f.x > d.lo.x + 1 && f.x < d.hi.x - 1) xs.push_back(f.x);
    if (f.y > d.lo.y + 1 && f.y < d.hi.y - 1) ys.push_back(f.y);
  }
  const double top = v.panel.empty() ? 0 : (d.hi.y - v.oy) / v.scale;
  const double right = (v.breaks.map(d.hi.x) - v.ox) / v.scale;
  (void)top;
  double below = -9;
  auto chain = [&](const std::vector<double>& model, bool horizontal, double at) {
    std::vector<double> paper, values;
    for (double m : model) paper.push_back(horizontal ? (v.breaks.map(m) - v.ox) / v.scale : (m - v.oy) / v.scale);
    for (std::size_t i = 0; i + 1 < model.size(); ++i) values.push_back(model[i + 1] - model[i]);
    if (horizontal) v.panel.dimAcross(paper, values, 0, at);
    else v.panel.dimUp(paper, values, 0, at);
  };
  xs.push_back(d.lo.x), xs.push_back(d.hi.x);
  const auto along = places(xs);
  if (along.size() > 2) {
    chain(along, true, below);
    below -= 8;
  }
  if (overall) chain({d.lo.x, d.hi.x}, true, below);
  if (across) {
    double left = -9;
    ys.push_back(d.lo.y), ys.push_back(d.hi.y);
    const auto up = places(ys);
    if (up.size() > 2) {
      chain(up, false, left);
      left -= 8;
    }
    chain({d.lo.y, d.hi.y}, false, left);
  }
  // Hole sizes.
  for (auto& [key, count] : groups) {
    std::string note = std::to_string(count) + " x DIA " + whole(key.first / 10.0);
    if (key.second > 0) note = std::to_string(count) + " x SLOT " + whole(key.first / 10.0) + "x" + whole((key.first + key.second) / 10.0);
    const Point tip = sample[key];
    v.panel.leader(tip, v.panel.place(tip, sheet::textWidth(note), 1.5, 3.5, right, (d.hi.y - v.oy) / v.scale), note);
  }
}

// ---- the sheet ---------------------------------------------------------------------------------

struct Paper {
  const char* name;
  double w, h;
};
constexpr Paper kA4{"A4", 297, 210}, kA3{"A3", 420, 297}, kA2{"A2", 594, 420}, kA1{"A1", 841, 594}, kA0{"A0", 1189, 841};

// A set of panels placed about each other: `front` with a view below, above and to the right of it,
// and more panels set out in rows beneath. Tables go to the top right.
struct Layout {
  Panel front, below, above, side;
  std::vector<std::pair<std::string, Panel>> more;    // caption, panel
  std::vector<Panel> tables;
  std::string frontCaption, belowCaption, aboveCaption, sideCaption;
};

struct Placedsheet {
  Panel content;
  bool fits = false;
  double used = 0;
};

Placedsheet arrange(const Layout& l, const Paper& paper, double gap = 12) {
  Placedsheet out;
  const double m = 7, pad = 8;
  const double left = m + pad, right = paper.w - m - pad, top = paper.h - m - pad, bottom = m + 36;
  // Tables, in a column down the right.
  double tw = 0, th = 0;
  for (const Panel& t : l.tables) tw = std::max(tw, t.width()), th += t.height() + 5;
  double ty = top;
  for (const Panel& t : l.tables) {
    out.content.add(t, right - tw - t.x0, ty - t.y1);
    ty -= t.height() + 5;
  }
  const double viewRight = tw > 0 ? right - tw - gap : right;
  // The views: a column (above, front, below) with the side view beside the front.
  auto cap = [](const Panel& p, const std::string& c) {
    Panel q = p;
    if (!c.empty() && !p.empty()) q.text({(p.x0 + p.x1) / 2, p.y0 - 4.5}, c, sheet::kText, 3, 0, 0, true);
    return q;
  };
  const Panel front = cap(l.front, l.frontCaption), below = cap(l.below, l.belowCaption), above = cap(l.above, l.aboveCaption),
              side = cap(l.side, l.sideCaption);
  const double colLeft = std::min({front.empty() ? 0 : front.x0, below.empty() ? 0 : below.x0, above.empty() ? 0 : above.x0});
  const double colRight = std::max({front.empty() ? 0 : front.x1, below.empty() ? 0 : below.x1, above.empty() ? 0 : above.x1});
  double y = top;
  auto put = [&](const Panel& p, double& at) {
    if (p.empty()) return std::pair<double, double>{0, 0};
    const double dy = at - p.y1;
    out.content.add(p, left - colLeft, dy);
    at = dy + p.y0 - gap;
    return std::pair<double, double>{dy, 0};
  };
  put(above, y);
  const double frontDy = front.empty() ? 0 : y - front.y1;
  put(front, y);
  put(below, y);
  double sideRight = left - colLeft + colRight;
  double sideLow = top;
  if (!side.empty()) {
    const double dx = left - colLeft + colRight + gap - side.x0;
    out.content.add(side, dx, frontDy);   // level with the front view
    sideRight = dx + side.x1;
    sideLow = frontDy + side.y0;
  }
  bool fits = y + gap >= bottom - 0.01 && sideLow >= bottom - 0.01 && std::max(left - colLeft + colRight, sideRight) <= viewRight + 0.01 &&
              ty >= bottom - 5 && (frontDy + (side.empty() ? 0 : side.y1)) <= paper.h - m - 1;
  // The other panels, in rows: first beside the views, then under them.
  struct Area {
    double x0, x1, x, rowTop, rowLow;
    bool put(Panel& into, const Panel& q, double gapBetween, double floor) {
      double atX = x, top = rowTop, low = rowLow;
      if (atX + q.width() > x1 && atX > x0) atX = x0, top = low - gapBetween;
      if (atX + q.width() > x1 + 0.01 || top - q.height() < floor - 0.01) return false;
      into.add(q, atX - q.x0, top - q.y1);
      x = atX + q.width() + gapBetween, rowTop = top, rowLow = std::min(low, top - q.height());
      return true;
    }
  };
  const double viewsRight = std::max(left - colLeft + colRight, sideRight) + gap;
  Area beside{viewsRight, viewRight, viewsRight, top, top};
  Area under{left, viewRight, left, y, y};
  for (const auto& [caption, p] : l.more) {
    if (p.empty()) continue;
    const Panel q = cap(p, caption);
    if (!beside.put(out.content, q, gap, bottom) && !under.put(out.content, q, gap, bottom)) {
      fits = false;
      under.x = left;
      out.content.add(q, left - q.x0, y - q.y1);
    }
  }
  out.fits = fits;
  // How much of the space inside the frame the views and tables take.
  auto area = [](const Panel& q) { return q.width() * q.height(); };
  double covered = area(front) + area(below) + area(above) + area(side);
  for (const auto& [caption, p] : l.more) covered += area(p);
  for (const Panel& t : l.tables) covered += area(t);
  out.used = covered / ((right - left) * (top - bottom));
  return out;
}

// Tries sheets and scales until everything fits: the largest drawing on the smallest sheet first.
template <class Build>
Sheet settle(const Build& build, const std::vector<Paper>& papers, const std::vector<double>& scales, double preferred,
             sheet::TitleBlock block, const DrawingRecord& record) {
  auto finish = [&](const Paper& paper, double s, const Placedsheet& p) {
    Sheet out;
    out.used = p.used;
    out.crossed = p.content.crossed;
    out.scale = s;
    out.size = paper.name;
    block.scale = "1:" + whole(s);
    block.size = paper.name;
    out.page = sheet::page(paper.w, paper.h, block, p.content);
    return out;
  };
  std::vector<Paper> use = papers;
  if (!record.sheet.empty()) {
    std::erase_if(use, [&](const Paper& p) { return record.sheet != p.name; });
    if (use.empty()) use = papers;
  }
  if (record.scale > 0) {
    const Layout l = build(record.scale);
    for (const Paper& p : use) {
      const Placedsheet s = arrange(l, p);
      if (s.fits) return finish(p, record.scale, s);
    }
    Sheet out = finish(use.back(), record.scale, arrange(l, use.back()));
    out.notes.push_back("Does not fit at 1:" + whole(record.scale) + ".");
    return out;
  }
  std::map<double, Layout> made;
  auto layout = [&](double s) -> const Layout& {
    auto it = made.find(s);
    if (it == made.end()) it = made.emplace(s, build(s)).first;
    return it->second;
  };
  // Spread the views over the paper as far as they still fit.
  auto spread = [&](const Paper& p, double s) {
    Placedsheet best = arrange(layout(s), p);
    for (double gap : {20.0, 30.0, 42.0}) {
      Placedsheet wider = arrange(layout(s), p, gap);
      if (!wider.fits) break;
      best = std::move(wider);
    }
    return finish(p, s, best);
  };
  for (double limit : {preferred, scales.back()})
    for (std::size_t i = 0; i < use.size(); ++i)
      for (double s : scales) {
        if (s > limit) break;
        const Placedsheet placed = arrange(layout(s), use[i]);
        if (!placed.fits) continue;
        // Half a sheet of nothing: a smaller sheet at the next scale down reads better.
        if (placed.used < 0.45)
          for (std::size_t k = 0; k < i; ++k)
            for (double t : scales)
              if (t > s && t <= preferred * 1.5 && arrange(layout(t), use[k]).fits) return spread(use[k], t);
        return spread(use[i], s);
      }
  Sheet out = finish(use.back(), scales.back(), arrange(layout(scales.back()), use.back()));
  out.notes.push_back("Too big for the largest sheet.");
  return out;
}

sheet::TitleBlock blockFor(const Document& doc, const DrawingRecord& r, const std::string& title) {
  const Project pr = project(doc);
  auto setting = [&](const char* k, const std::string& otherwise) {
    auto it = pr.settings.find(k);
    return it == pr.settings.end() ? otherwise : it->second;
  };
  sheet::TitleBlock b;
  b.project = setting("project", sheets::titleValue(doc, "Project"));
  b.client = setting("client", "");
  b.title = r.title1.empty() ? title : r.title1;
  b.name = r.name;
  b.mark = r.mark;
  b.revision = r.revision;
  b.date = sheets::dateToday();
  return b;
}

// ---- single part -------------------------------------------------------------------------------

ObjectId partWithMark(const Document& doc, const std::string& mark, const std::map<ObjectId, Marks>& all) {
  for (auto& [id, m] : all)
    if (m.part == mark) return id;
  return kNoObject;
}

// Views of one piece as a part drawing shows it.
Layout partViews(const Document& doc, ObjectId id, double scale) {
  Layout out;
  const Entity& e = *entityOf(doc, id);
  const PartData& p = *e.as<PartData>();
  const Piece piece = pieceOf(doc, id);
  const std::vector<Piece> one{piece};
  if (p.form == PartData::PlateForm) {
    const parts::Frame f = plateFrame(p);
    View face = makeView(one, camera(f.x, f.y), scale, false);
    dimension(face, piece, true);
    out.front = std::move(face.panel);
    View edge = makeView(one, camera(f.z, f.y), scale, false);
    if (!edge.drawn.empty()) {
      const double t = plateThickness(p.profile);
      edge.panel.dimAcross({0, t / scale}, {t}, 0, -8);
    }
    out.side = std::move(edge.panel);
    return out;
  }
  const parts::Frame f = memberFrame(p);
  const double len = cutLength(e);
  const bool pieceIsRound = [&] {
    const auto s = sectionFor(p.profile);
    return s && (s->shape == parts::Shape::Pipe || s->shape == parts::Shape::Rod);
  }();
  // Where things happen along the piece, to know what can be left out.
  std::vector<double> features;
  for (const Bore& b : piece.holes) features.push_back(f.localPoint(b.at).x);
  for (const Vec3& c : piece.corners) features.push_back(f.localPoint(c).x);
  double lo = 1e300, hi = -1e300;
  for (const auto& t : piece.tris)
    for (const Vec3& q : t) {
      const double x = q.dot(f.x);
      lo = std::min(lo, x), hi = std::max(hi, x);
    }
  std::vector<double> alongView;
  const double start = f.origin.dot(f.x);
  for (double x : features)
    if (x + start > lo - 1 && x + start < hi + 1) alongView.push_back(x + start);
  const Breaks breaks = len / scale > 220 ? breaksFor(alongView, lo, hi, scale) : Breaks{};

  View front = makeView(one, camera(f.x, f.y), scale, true, breaks);
  dimension(front, piece, true);
  // An end cut on a slope: how far the top and the bottom edge stop short of the overall length.
  if (!pieceIsRound && !front.drawn.empty()) {
    const view::Drawn& d = front.drawn;
    for (const bool upper : {true, false}) {
      const double edge = upper ? d.hi.y : d.lo.y;
      double first = 1e300, last = -1e300;
      for (const auto& t : piece.tris)
        for (const Vec3& q : t) {
          const view::Flat at = front.cam.flat(q);
          if (std::fabs(at.y - edge) < 0.5) first = std::min(first, at.x), last = std::max(last, at.x);
        }
      if (first > last) continue;
      const double foot = (edge - front.oy) / front.scale, line = upper ? foot + 8 : foot - 24;
      auto setback = [&](double from, double to) {
        if (to - from < 2) return;
        front.panel.dimAcross({(front.breaks.map(from) - front.ox) / front.scale, (front.breaks.map(to) - front.ox) / front.scale},
                              {to - from}, foot, line);
      };
      setback(d.lo.x, first);
      setback(last, d.hi.x);
    }
  }
  out.front = std::move(front.panel);
  // The flanges are drawn when something is drilled or cut in them.
  bool top = false, bottom = false;
  for (const Bore& b : piece.holes)
    if (std::fabs(b.dir.dot(f.y)) > 0.9) (f.localPoint(b.at).y > 0 ? top : bottom) = true;
  if (!pieceIsRound) {
    auto flange = [&](const view::Camera& cam) {
      View v = makeView(one, cam, scale, false, breaks);
      dimension(v, piece, true);
      return std::move(v.panel);
    };
    // First angle projection: the view from above is drawn below.
    if (top) out.below = flange(camera(f.x, f.y * 0 - f.z)), out.belowCaption = "TOP";
    if (bottom) out.above = flange(camera(f.x, f.z)), out.aboveCaption = "BOTTOM";
  }
  View end = makeView(one, camera(f.z, f.y), std::min(scale, 10.0), false);
  if (!end.drawn.empty()) {
    const double w = (end.drawn.hi.x - end.drawn.lo.x), h = (end.drawn.hi.y - end.drawn.lo.y), s = end.scale;
    end.panel.dimAcross({0, w / s}, {w}, 0, -8);
    end.panel.dimUp({0, h / s}, {h}, 0, -8);
  }
  out.side = std::move(end.panel);
  if (std::min(scale, 10.0) != scale) out.sideCaption = "1:" + whole(std::min(scale, 10.0));
  return out;
}

std::string partLine(const Document& doc, ObjectId id, int quantity) {
  const Entity& e = *entityOf(doc, id);
  const PartData& p = *e.as<PartData>();
  return std::to_string(quantity) + " OFF   " + p.profile + "   " + p.material + "   L=" + whole(std::round(cutLength(e))) + "   " +
         fix(weightOf(e), 1) + " kg";
}

Sheet renderPart(const Document& doc, const DrawingRecord& r) {
  const auto all = marksOf(doc);
  const ObjectId id = partWithMark(doc, r.mark, all);
  if (id == kNoObject) throw std::runtime_error("No part carries the mark " + r.mark + " any more.");
  int quantity = 0;
  for (auto& [k, m] : all) quantity += m.part == r.mark;
  // Which assemblies the piece goes into: how many of each, and how many of the piece in one.
  std::map<std::string, std::pair<int, int>> into;
  for (const Assembly& a : assembliesOf(doc)) {
    int here = 0;
    for (ObjectId part : a.parts)
      if (auto m = all.find(part); m != all.end() && m->second.part == r.mark) ++here;
    const auto main = all.find(a.main);
    if (!here || main == all.end() || main->second.assembly.empty()) continue;
    auto& [times, each] = into[main->second.assembly];
    ++times, each = here;
  }
  std::vector<std::vector<std::string>> rows;
  for (const auto& [mark, v] : into) rows.push_back({mark, std::to_string(v.first), std::to_string(v.second)});
  auto build = [&](double s) {
    Layout l = partViews(doc, id, s);
    l.frontCaption = r.mark + "   " + partLine(doc, id, quantity);
    if (!rows.empty()) l.tables.push_back(sheet::table("IN ASSEMBLY", {"Assembly", "No. of them", "In each"}, rows));
    return l;
  };
  // Members at the usual workshop scales; plates may go larger.
  const bool plate = entityOf(doc, id)->as<PartData>()->form == PartData::PlateForm;
  return settle(build, {kA3, kA2, kA1}, plate ? std::vector<double>{2, 5, 10, 15, 20, 25, 50} : std::vector<double>{5, 10, 15, 20, 25, 50},
                15, blockFor(doc, r, "Single part " + r.mark), r);
}

// ---- assembly ----------------------------------------------------------------------------------

// A weld symbol at a clear place beside the view; "typ." when the one stands for several.
void weldMark(View& v, const WeldData& w, const std::vector<Vec3>& runs, bool typical) {
  std::vector<Point> tips;
  for (const Vec3& run : runs) tips.push_back(v.of(run));
  const double width = typical ? 20 : 12;
  Point tip;
  const Point at = v.panel.placeAny(tips, tip, width, 4, 5, (v.breaks.map(v.drawn.hi.x) - v.ox) / v.scale, (v.drawn.hi.y - v.drawn.lo.y) / v.scale);
  // The symbol stands at the near end of the note, the word after it.
  const bool left = at.x < tip.x;
  const Point symbol{left && typical ? at.x + 8 : at.x, at.y};
  v.panel.weld(tip, symbol, whole(w.above.type ? w.above.size : w.below.size), w.above.type, w.below.type, w.around, w.site);
  if (typical) v.panel.text({left ? at.x + 7 : at.x + 13, at.y - 1}, "typ.", sheet::kText, 2.5, 0, left ? 1 : -1);
}

// Part marks beside what they name, spread so that they do not sit on each other.
void markPieces(View& v, const std::vector<std::pair<Vec3, std::string>>& at) {
  if (v.drawn.empty()) return;
  const double top = (v.drawn.hi.y - v.drawn.lo.y) / v.scale, right = (v.breaks.map(v.drawn.hi.x) - v.ox) / v.scale;
  std::vector<std::pair<Point, std::string>> marks;
  for (auto& [p, s] : at) marks.push_back({v.of(p), s});
  std::sort(marks.begin(), marks.end(), [](const auto& a, const auto& b) { return a.first.x < b.first.x; });
  for (auto& [p, s] : marks) v.panel.leader(p, v.panel.place(p, sheet::textWidth(s), 1.5, 3.5, right, top), s);
}

struct Box3 {
  Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
  void add(const Vec3& p) {
    lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
    hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
  }
  Vec3 centre() const { return (lo + hi) * 0.5; }
};
Box3 boxOf(const Piece& p, const parts::Frame* f = nullptr) {
  Box3 b;
  for (const auto& t : p.tris)
    for (const Vec3& q : t) b.add(f ? f->localPoint(q) : q);
  return b;
}

Sheet renderAssembly(const Document& doc, const DrawingRecord& r) {
  const auto all = marksOf(doc);
  const auto groups = assembliesOf(doc);
  const Assembly* a = nullptr;
  int quantity = 0;
  for (const Assembly& g : groups) {
    const auto m = all.find(g.main);
    if (m == all.end() || m->second.assembly != r.mark) continue;
    if (!a) a = &g;
    ++quantity;
  }
  if (!a) throw std::runtime_error("No assembly carries the mark " + r.mark + " any more.");
  const PartData& main = *entityOf(doc, a->main)->as<PartData>();
  const parts::Frame f = main.form == PartData::Beam ? memberFrame(main) : plateFrame(main);
  std::vector<Piece> pieces;
  for (ObjectId id : a->parts) pieces.push_back(pieceOf(doc, id));
  std::vector<Piece> drawnPieces = pieces;
  for (ObjectId id : a->bolts) drawnPieces.push_back(pieceOf(doc, id));
  Box3 whole_;
  for (const Piece& p : pieces) {
    const Box3 b = boxOf(p);
    whole_.add(b.lo), whole_.add(b.hi);
  }
  const Box3 local = [&] {
    Box3 b;
    for (const Piece& p : pieces) {
      const Box3 q = boxOf(p, &f);
      b.add(q.lo), b.add(q.hi);
    }
    return b;
  }();
  std::vector<WeldData> welds;
  for (ObjectId id : a->welds) welds.push_back(*entityOf(doc, id)->as<WeldData>());

  auto build = [&](double s) {
    Layout out;
    const double start = f.origin.dot(f.x);
    std::vector<double> features;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      for (const Bore& b : pieces[i].holes) features.push_back(f.localPoint(b.at).x + start);
      for (const Vec3& c : pieces[i].corners) features.push_back(f.localPoint(c).x + start);
      if (i) {
        const Box3 q = boxOf(pieces[i], &f);
        features.push_back(q.lo.x + start), features.push_back(q.hi.x + start);
      }
    }
    const double lo = local.lo.x + start, hi = local.hi.x + start;
    const Breaks breaks = (hi - lo) / s > 250 ? breaksFor(features, lo, hi, s) : Breaks{};
    View front = makeView(drawnPieces, camera(f.x, f.y), s, true, breaks);
    View top = makeView(drawnPieces, camera(f.x, f.z * -1.0), s, false, breaks);
    // Running places of the pieces from the start of the main part, and the overall length.
    if (!front.drawn.empty()) {
      std::vector<double> xs{lo, hi};
      for (std::size_t i = 1; i < pieces.size(); ++i) xs.push_back(boxOf(pieces[i], &f).lo.x + start);
      for (const Bore& b : pieces[0].holes)
        if (std::fabs(b.dir.dot(front.cam.towards())) > 0.95) xs.push_back(f.localPoint(b.at).x + start);
      const auto along = places(xs);
      std::vector<double> paper, values;
      for (double x : along) paper.push_back((breaks.map(x) - front.ox) / s);
      for (std::size_t i = 0; i + 1 < along.size(); ++i) values.push_back(along[i + 1] - along[i]);
      double below = -9;
      if (along.size() > 2) front.panel.dimAcross(paper, values, 0, below), below -= 8;
      front.panel.dimAcross({paper.front(), paper.back()}, {along.back() - along.front()}, 0, below);
      std::vector<double> ys{front.drawn.lo.y, front.drawn.hi.y};
      for (const Bore& b : pieces[0].holes)
        if (std::fabs(b.dir.dot(front.cam.towards())) > 0.95) ys.push_back(front.cam.flat(b.at).y);
      const auto up = places(ys);
      std::vector<double> py, vy;
      for (double y : up) py.push_back((y - front.oy) / s);
      for (std::size_t i = 0; i + 1 < up.size(); ++i) vy.push_back(up[i + 1] - up[i]);
      double left = -9;
      if (up.size() > 2) front.panel.dimUp(py, vy, 0, left), left -= 8;
      front.panel.dimUp({py.front(), py.back()}, {up.back() - up.front()}, 0, left);
    }
    std::vector<std::pair<Vec3, std::string>> tags;
    std::set<std::string> tagged;
    for (std::size_t i = 0; i < a->parts.size(); ++i) {
      const std::string mark = all.at(a->parts[i]).shownPart();
      if (tagged.insert(mark).second) tags.push_back({boxOf(pieces[i]).centre(), mark});
    }
    markPieces(front, tags);
    // Welds, one symbol for each kind.
    std::map<std::string, std::pair<const WeldData*, std::vector<Vec3>>> kinds;
    std::vector<std::string> order;
    for (const WeldData& w : welds) {
      if (w.path.empty()) continue;
      const std::string key = whole(w.above.size) + "/" + whole(w.below.size) + (w.around ? "o" : "");
      auto [it, fresh] = kinds.emplace(key, std::make_pair(&w, std::vector<Vec3>{}));
      if (fresh) order.push_back(key);
      for (const auto& [a, b] : w.path) it->second.second.push_back((a + b) * 0.5);
    }
    for (const std::string& key : order) {
      if (front.drawn.empty()) break;
      const auto& [w, runs] = kinds.at(key);
      weldMark(front, *w, runs, runs.size() > 1);
    }
    // Holes in the main part's flange are placed on the view from above.
    bool flangeHoles = false;
    for (const Bore& b : pieces[0].holes) flangeHoles = flangeHoles || std::fabs(b.dir.dot(top.cam.towards())) > 0.95;
    if (flangeHoles) dimension(top, pieces[0], false, false);
    out.front = std::move(front.panel);
    out.below = std::move(top.panel);
    out.belowCaption = "TOP";
    std::vector<Piece> nearEnd;
    const double half = (local.lo.x + local.hi.x) / 2;
    for (std::size_t i = 0; i < drawnPieces.size(); ++i) {
      const Box3 q = boxOf(drawnPieces[i], &f);
      if (i == 0 || q.lo.x <= half) nearEnd.push_back(drawnPieces[i]);
    }
    View end = makeView(nearEnd, camera(f.z, f.y), std::min(s, 10.0), false);
    out.side = std::move(end.panel);
    out.sideCaption = "END" + (std::min(s, 10.0) != s ? "  1:" + whole(std::min(s, 10.0)) : std::string());
    out.frontCaption = r.mark + "   " + std::to_string(quantity) + " OFF";
    // Every hole in a fitting with its gauge and edge sizes: the fitting drawn flat.
    std::set<std::string> flat;
    for (std::size_t i = 1; i < a->parts.size(); ++i) {
      const Entity& e = *entityOf(doc, a->parts[i]);
      const std::string mark = all.at(a->parts[i]).shownPart();
      if (e.holes.empty() || e.as<PartData>()->form != PartData::PlateForm || !flat.insert(mark).second) continue;
      const double ps = std::min(s, 10.0);
      Layout v = partViews(doc, a->parts[i], ps);
      out.more.push_back({mark + "  " + e.as<PartData>()->profile + (ps != s ? "  1:" + whole(ps) : ""), std::move(v.front)});
    }
    // Part list and totals.
    std::map<std::string, std::pair<int, ObjectId>> by;
    for (ObjectId id : a->parts) ++by[all.at(id).shownPart()].first, by[all.at(id).shownPart()].second = id;
    std::vector<std::vector<std::string>> rows;
    double total = 0, area = 0;
    for (auto& [mark, v] : by) {
      const Entity& e = *entityOf(doc, v.second);
      total += weightOf(e) * v.first, area += areaOf(e) * v.first;
      rows.push_back({mark, std::to_string(v.first), e.as<PartData>()->profile, e.as<PartData>()->material,
                      whole(std::round(cutLength(e))), fix(weightOf(e) * v.first, 1)});
    }
    rows.push_back({"Total", "", "", "", "", fix(total, 1)});
    out.tables.push_back(sheet::table("PARTS FOR ONE " + r.mark + "  (" + fix(area, 2) + " m2)", {"Mark", "No.", "Profile", "Material", "Length", "kg"}, rows));
    if (!a->bolts.empty()) {
      std::map<std::string, int> bolts;
      for (ObjectId id : a->bolts) {
        const Entity& e = *entityOf(doc, id);
        bolts[boltName(*e.as<BoltData>(), e.boltLength)] += int(e.boltAt.size());
      }
      rows.clear();
      for (auto& [n, c] : bolts) rows.push_back({n, std::to_string(c)});
      out.tables.push_back(sheet::table("SHOP BOLTS", {"Bolt", "No."}, rows));
    }
    return out;
  };
  return settle(build, {kA3, kA2, kA1}, {5, 10, 15, 20, 25, 50}, 15, blockFor(doc, r, "Assembly " + r.mark), r);
}

// ---- connection --------------------------------------------------------------------------------

struct Connection {
  ObjectId joint = kNoObject;
  std::vector<ObjectId> inputs, plates, bolts, welds;
};

Connection connectionOf(const Document& doc, ObjectId joint) {
  Connection c;
  c.joint = joint;
  const JointData& j = *entityOf(doc, joint)->as<JointData>();
  c.inputs = j.inputs;
  for (ObjectId id : steelObjects(doc)) {
    const Entity& e = *entityOf(doc, id);
    if (e.owner != joint) continue;
    if (e.as<PartData>()) c.plates.push_back(id);
    else if (e.as<BoltData>()) c.bolts.push_back(id);
    else if (e.as<WeldData>()) c.welds.push_back(id);
  }
  return c;
}

// Equal connections make one drawing: the component, its settings, the sections that meet and at what
// angles, and what was made of them.
std::string connectionKey(const Document& doc, ObjectId joint) {
  const Connection c = connectionOf(doc, joint);
  const JointData& j = *entityOf(doc, joint)->as<JointData>();
  std::ostringstream os;
  os << j.number;
  for (auto& [k, v] : j.values) os << ";" << k << "=" << v;
  std::vector<Vec3> axes;
  for (ObjectId id : c.inputs) {
    const PartData& p = *entityOf(doc, id)->as<PartData>();
    os << "|" << p.profile;
    if (p.form == PartData::Beam) axes.push_back(memberFrame(p).x);
  }
  for (std::size_t i = 1; i < axes.size(); ++i) os << "|a" << std::llround(std::fabs(axes[0].dot(axes[i])) * 200);
  std::vector<std::string> made;
  for (ObjectId id : c.plates) {
    const Entity& e = *entityOf(doc, id);
    made.push_back(e.as<PartData>()->profile + "x" + whole(std::round(cutLength(e))) + "h" + std::to_string(e.holes.size()));
  }
  for (ObjectId id : c.bolts) {
    const Entity& e = *entityOf(doc, id);
    made.push_back(std::to_string(e.boltAt.size()) + boltName(*e.as<BoltData>(), e.boltLength));
  }
  std::sort(made.begin(), made.end());
  for (auto& m : made) os << "|" << m;
  return os.str();
}

std::uint64_t hashOf(const std::string& s) {
  std::uint64_t h = 1469598103934665603ull;
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  return h;
}

Sheet renderConnection(const Document& doc, const DrawingRecord& r) {
  const ObjectId joint = r.view.rfind("joint:", 0) == 0 ? ObjectId(std::stoull(r.view.substr(6))) : kNoObject;
  const Entity* je = entityOf(doc, joint);
  if (!je || !je->as<JointData>()) throw std::runtime_error("The connection of " + r.mark + " is gone.");
  const JointData& j = *je->as<JointData>();
  const Connection c = connectionOf(doc, joint);
  const auto all = marksOf(doc);
  int used = 0;
  const std::string key = connectionKey(doc, joint);
  for (ObjectId id : steelObjects(doc))
    if (entityOf(doc, id)->as<JointData>() && connectionKey(doc, id) == key) ++used;

  // The joint's own axes: up along the main member if it stands, else world up; front looks at the plane of the members.
  const PartData& main = *entityOf(doc, c.inputs.front())->as<PartData>();
  const parts::Frame fm = main.form == PartData::Beam ? memberFrame(main) : plateFrame(main);
  Vec3 sec = fm.z;
  Vec3 at = j.picks.empty() ? fm.origin : j.picks.front();
  if (c.inputs.size() > 1) {
    const PartData& s = *entityOf(doc, c.inputs[1])->as<PartData>();
    if (s.form == PartData::Beam) {
      const parts::Frame fs = memberFrame(s);
      sec = fs.x;
      if ((at - fs.origin).dot(fs.x) > cutLength(*entityOf(doc, c.inputs[1])) / 2) sec = sec * -1.0;
    }
  }
  const bool mainStands = std::fabs(fm.x.z) > 0.7;
  Vec3 up = mainStands ? fm.x * (fm.x.z < 0 ? -1.0 : 1.0) : Vec3{0, 0, 1};
  Vec3 front = mainStands ? sec.cross(up) : fm.x.cross(up);
  if (!mainStands && std::fabs(sec.dot(fm.x)) < 0.9) front = sec.cross(up);
  if (front.length() < 0.2) front = fm.z;
  front = front.normalized();
  up = (up - front * up.dot(front)).normalized();
  const Vec3 right = up.cross(front).normalized();
  parts::Frame zoneFrame{at, right, up, front};

  std::vector<Piece> pieces;
  for (ObjectId id : c.inputs) pieces.push_back(pieceOf(doc, id));
  const std::size_t firstMade = pieces.size();
  for (ObjectId id : c.plates) pieces.push_back(pieceOf(doc, id));
  for (ObjectId id : c.bolts) pieces.push_back(pieceOf(doc, id));
  for (ObjectId id : c.welds) pieces.push_back(pieceOf(doc, id));

  // The box of what the connection made, with room to see the members run off.
  Box3 box;
  for (std::size_t i = firstMade; i < pieces.size(); ++i)
    for (const auto& t : pieces[i].tris)
      for (const Vec3& q : t) box.add(zoneFrame.localPoint(q));
  for (ObjectId id : c.bolts)
    for (const Vec3& q : entityOf(doc, id)->boltAt) box.add(zoneFrame.localPoint(q));
  if (box.hi.x < box.lo.x) box.add({-200, -200, -200}), box.add({200, 200, 200});
  double depth = 0;
  for (ObjectId id : c.inputs)
    if (const auto s = sectionFor(entityOf(doc, id)->as<PartData>()->profile)) depth = std::max(depth, std::max(s->h, s->b));
  const double margin = std::max(120.0, 0.7 * depth);
  const Vec3 pad{margin, margin, margin};
  const view::Zone zone{zoneFrame, box.lo - pad, box.hi + pad};

  std::vector<BoltData> bolts;
  auto build = [&](double s) {
    Layout out;
    auto one = [&](const Vec3& rt, const Vec3& u, bool hidden) { return makeView(pieces, camera(rt, u), s, hidden, {}, zone); };
    View f = one(right, up, true);
    View side = one(front * -1.0, up, true);
    View top = one(right, front * -1.0, true);
    // Bolt places and hole chains from the work point, on the front and side views.
    auto boltDims = [&](View& v) {
      if (v.drawn.empty()) return;
      const Vec3 n = v.cam.towards();
      std::vector<double> xs, ys;
      std::set<std::string> noted;
      std::vector<std::pair<Point, std::string>> notes;   // placed once the sizes are on
      // One note per kind of bolt, with all of them that are seen face on.
      std::map<std::string, std::size_t> ofKind;
      auto kindOf = [](const Entity& e) {
        const BoltData& b = *e.as<BoltData>();
        return boltName(b, e.boltLength) + " " + b.standard.substr(b.standard.find('-') + 1);
      };
      for (ObjectId id : c.bolts) {
        const Entity& e = *entityOf(doc, id);
        if (std::fabs(e.as<BoltData>()->normal.normalized().dot(n)) >= 0.95) ofKind[kindOf(e)] += e.boltAt.size();
      }
      const view::Flat work = v.cam.flat(at);
      for (ObjectId id : c.bolts) {
        const Entity& e = *entityOf(doc, id);
        const BoltData& b = *e.as<BoltData>();
        if (std::fabs(b.normal.normalized().dot(n)) < 0.95) continue;
        for (const Vec3& p : e.boltAt) {
          const view::Flat q = v.cam.flat(p);
          xs.push_back(q.x), ys.push_back(q.y);
        }
        const std::string note = std::to_string(ofKind[kindOf(e)]) + " " + kindOf(e);
        if (!e.boltAt.empty() && noted.insert(note).second) {
          notes.push_back({v.of(e.boltAt.front()), note});
        }
      }
      if (xs.empty()) return;
      xs.push_back(work.x), ys.push_back(work.y);
      auto chain = [&](std::vector<double> m, bool across) {
        m = places(m);
        if (m.size() < 2) return;
        std::vector<double> paper, values;
        for (double q : m) paper.push_back((q - (across ? v.ox : v.oy)) / s);
        for (std::size_t i = 0; i + 1 < m.size(); ++i) values.push_back(m[i + 1] - m[i]);
        if (across) v.panel.dimAcross(paper, values, 0, -9);
        else v.panel.dimUp(paper, values, 0, -9);
      };
      chain(xs, true);
      chain(ys, false);
      for (const auto& [tip, note] : notes)
        v.panel.leader(tip, v.panel.place(tip, sheet::textWidth(note), 1.5, 3.5, (v.drawn.hi.x - v.ox) / s, (v.drawn.hi.y - v.oy) / s), note);
    };
    boltDims(f);
    boltDims(side);
    // Axes through the work point.
    for (View* v : {&f, &side, &top}) {
      if (v->drawn.empty()) continue;
      const Point w = v->of(at);
      const double wx = (v->drawn.hi.x - v->ox) / s, wy = (v->drawn.hi.y - v->oy) / s;
      v->panel.line({-3, w.y}, {wx + 3, w.y}, sheet::kAxis);
      v->panel.line({w.x, -3}, {w.x, wy + 3}, sheet::kAxis);
    }
    std::vector<std::pair<Vec3, std::string>> tags;
    std::set<std::string> tagged;
    for (std::size_t i = 0; i < c.inputs.size() + c.plates.size(); ++i) {
      const ObjectId id = pieces[i].id;
      const auto m = all.find(id);
      const std::string tag = m == all.end() || m->second.part.empty() ? entityOf(doc, id)->as<PartData>()->profile : m->second.shownPart();
      Box3 b;
      for (const auto& t : pieces[i].tris)
        for (const Vec3& q : t) {
          const Vec3 l = zoneFrame.localPoint(q);
          b.add({std::clamp(l.x, zone.lo.x, zone.hi.x), std::clamp(l.y, zone.lo.y, zone.hi.y), std::clamp(l.z, zone.lo.z, zone.hi.z)});
        }
      if (b.hi.x >= b.lo.x && tagged.insert(tag).second) tags.push_back({zoneFrame.point(b.centre()), tag});
    }
    markPieces(f, tags);
    // One symbol for equal welds, marked typical.
    std::map<std::string, std::pair<const WeldData*, std::vector<Vec3>>> kinds;
    std::vector<std::string> order;
    for (ObjectId id : c.welds) {
      const WeldData& w = *entityOf(doc, id)->as<WeldData>();
      if (w.path.empty()) continue;
      const std::string wkey = whole(w.above.size) + "t" + std::to_string(w.above.type) + "/" + std::to_string(w.below.type) + (w.site ? "s" : "") + (w.around ? "o" : "");
      auto [it, fresh] = kinds.emplace(wkey, std::make_pair(&w, std::vector<Vec3>{}));
      if (fresh) order.push_back(wkey);
      for (const auto& [a, b] : w.path) it->second.second.push_back((a + b) * 0.5);
    }
    for (const std::string& wkey : order) {
      if (f.drawn.empty()) break;
      const auto& [w, runs] = kinds.at(wkey);
      weldMark(f, *w, runs, runs.size() > 1);
    }
    out.front = std::move(f.panel);
    out.frontCaption = "FRONT";
    out.side = std::move(side.panel);
    out.sideCaption = "SIDE";
    out.below = std::move(top.panel);
    out.belowCaption = "TOP";
    // A view from the corner, and each plate flat.
    const Vec3 dir = (front * 1.0 + right * 0.8 + up * 0.7).normalized();
    const Vec3 r3 = up.cross(dir).normalized();
    View iso = makeView(pieces, camera(r3, dir.cross(r3)), s * 1.3, false, {}, zone);
    out.more.push_back({"3D", std::move(iso.panel)});
    std::set<std::string> drawnPlates;
    for (ObjectId id : c.plates) {
      const Entity& e = *entityOf(doc, id);
      const auto m = all.find(id);
      const std::string mark = m == all.end() || m->second.part.empty() ? e.as<PartData>()->name : m->second.shownPart();
      const std::string sig = mark + e.as<PartData>()->profile + whole(std::round(cutLength(e))) + std::to_string(e.holes.size());
      if (!drawnPlates.insert(sig).second) continue;
      const double ps = std::min(s, 10.0);
      Layout v = partViews(doc, id, ps);
      out.more.push_back({mark + "  " + e.as<PartData>()->profile + (ps != s ? "  1:" + whole(ps) : ""), std::move(v.front)});
    }
    // Tables: equal parts and equal bolts share a row.
    std::vector<std::vector<std::string>> rows;
    std::vector<int> counts;
    auto count = [&](const std::vector<std::string>& row, int n) {
      const auto it = std::find(rows.begin(), rows.end(), row);
      if (it == rows.end()) rows.push_back(row), counts.push_back(n);
      else counts[std::size_t(it - rows.begin())] += n;
    };
    auto counted = [&](std::size_t column) {
      std::vector<std::vector<std::string>> t = rows;
      for (std::size_t i = 0; i < t.size(); ++i) t[i].insert(t[i].begin() + column, std::to_string(counts[i]));
      rows.clear(), counts.clear();
      return t;
    };
    std::vector<ObjectId> members = c.inputs;
    members.insert(members.end(), c.plates.begin(), c.plates.end());
    for (ObjectId id : members) {
      const Entity& e = *entityOf(doc, id);
      const auto m = all.find(id);
      count({m == all.end() ? "(?)" : m->second.shownPart(), e.as<PartData>()->profile, e.as<PartData>()->material,
             whole(std::round(cutLength(e)))},
            1);
    }
    out.tables.push_back(sheet::table("PARTS", {"Mark", "No.", "Profile", "Material", "Length"}, counted(1)));
    for (ObjectId id : c.bolts) {
      const Entity& e = *entityOf(doc, id);
      const BoltData& b = *e.as<BoltData>();
      count({boltName(b, e.boltLength), b.standard, fix(e.grip, 0), b.site ? "Site" : "Shop"}, int(e.boltAt.size()));
    }
    if (!rows.empty()) out.tables.push_back(sheet::table("BOLTS", {"Bolt", "Standard", "No.", "Grip", "Where"}, counted(2)));
    std::map<std::string, int> weldRows;
    for (ObjectId id : c.welds) {
      const WeldData& w = *entityOf(doc, id)->as<WeldData>();
      ++weldRows[whole(w.above.size) + " mm " + weldTypeName(w.above.type) + (w.below.type ? " both sides" : "") + (w.around ? ", all round" : "") +
                 (w.site ? ", site" : ", shop")];
    }
    for (auto& [n, k] : weldRows) rows.push_back({n, std::to_string(k)});
    if (!rows.empty()) out.tables.push_back(sheet::table("WELDS", {"Weld", "Runs"}, rows));
    rows.clear();
    rows.push_back({"Component", std::to_string(j.number) + "  " + j.name});
    rows.push_back({"Used at", std::to_string(used) + (used == 1 ? " place" : " places")});
    rows.push_back({"State", j.state == JointData::Ok ? "OK" : j.state == JointData::Problem ? "CHECK" : "FAILED"});
    for (const std::string& n : j.notes) rows.push_back({"Note", n});
    out.tables.push_back(sheet::table("CONNECTION", {"Item", "Value"}, rows));
    return out;
  };
  return settle(build, {kA3, kA2}, {5, 10, 15, 20}, 10, blockFor(doc, r, "Connection " + r.mark + "  " + j.name), r);
}

// ---- general arrangement -----------------------------------------------------------------------

struct GaView {
  std::string kind;     // plan, ex (grid line x = at), ey, 3d
  double at = 0;
};
GaView gaView(const std::string& v) {
  GaView out;
  std::stringstream ss(v);
  std::string a, b, c;
  std::getline(ss, a, ':');
  std::getline(ss, b, ':');
  std::getline(ss, c, ':');
  if (a == "plan") out.kind = "plan", out.at = b.empty() ? 0 : std::stod(b);
  else if (a == "elevation") out.kind = b == "x" ? "ex" : "ey", out.at = c.empty() ? 0 : std::stod(c);
  else out.kind = "3d";
  return out;
}

const GridData* gridOf(const Document& doc) {
  for (ObjectId id : steelObjects(doc))
    if (const GridData* g = entityOf(doc, id)->as<GridData>()) return g;
  return nullptr;
}

// The parts that a plan at a level or an elevation on a grid line shows.
std::vector<ObjectId> inView(const Document& doc, const GaView& v) {
  std::vector<ObjectId> out;
  for (ObjectId id : partIds(doc)) {
    const Entity& e = *entityOf(doc, id);
    const PartData& p = *e.as<PartData>();
    if (v.kind == "3d") {
      out.push_back(id);
      continue;
    }
    double lo = 1e300, hi = -1e300;
    for (const Vec3& q : p.points) {
      const double c = v.kind == "plan" ? q.z : v.kind == "ex" ? q.x : q.y;
      lo = std::min(lo, c), hi = std::max(hi, c);
    }
    if (p.points.empty()) continue;
    const bool near = v.kind == "plan" ? (lo <= v.at + 400 && hi >= v.at - 400) : (hi - v.at < 500 && v.at - lo < 500);
    if (near) out.push_back(id);
  }
  return out;
}

Sheet renderArrangement(const Document& doc, const DrawingRecord& r) {
  const GaView v = gaView(r.view);
  const std::vector<ObjectId> ids = inView(doc, v);
  if (ids.empty()) throw std::runtime_error("Nothing lies in this view any more.");
  const auto all = marksOf(doc);
  std::vector<Piece> pieces;
  for (ObjectId id : ids) pieces.push_back(pieceOf(doc, id));
  view::Camera cam = v.kind == "plan" ? camera({1, 0, 0}, {0, 1, 0})
                     : v.kind == "ex" ? camera({0, 1, 0}, {0, 0, 1})
                     : v.kind == "ey" ? camera({1, 0, 0}, {0, 0, 1})
                                      : camera({0.7071, 0.7071, 0}, {-0.4082, 0.4082, 0.8165});
  const GridData* grid = gridOf(doc);
  auto build = [&](double s) {
    Layout out;
    View view = makeView(pieces, cam, s, false);
    if (view.drawn.empty()) return out;
    // Grid lines with their names, and the distances between them.
    if (grid && v.kind != "3d") {
      auto names = [](const std::vector<std::string>& given, std::size_t i, bool letters) {
        if (i < given.size() && !given[i].empty()) return given[i];
        return letters ? std::string(1, char('A' + i % 26)) : std::to_string(i + 1);
      };
      double lo_y = view.drawn.lo.y, hi_y = view.drawn.hi.y, lo_x = view.drawn.lo.x, hi_x = view.drawn.hi.x;
      // The lines run the whole length of the grid, not only past what is modelled.
      auto reach = [](const std::vector<double>& at, double origin, double& lo, double& hi) {
        for (double q : at) lo = std::min(lo, q + origin), hi = std::max(hi, q + origin);
      };
      if (v.kind == "plan") reach(grid->x, grid->origin.x, lo_x, hi_x), reach(grid->y, grid->origin.y, lo_y, hi_y);
      else {
        reach(v.kind == "ex" ? grid->y : grid->x, v.kind == "ex" ? grid->origin.y : grid->origin.x, lo_x, hi_x);
        reach(grid->z, grid->origin.z, lo_y, hi_y);
      }
      auto lines = [&](const std::vector<double>& at, const std::vector<std::string>& given, bool letters, bool upright, double from,
                       double to) {
        std::vector<double> paper, values;
        for (std::size_t i = 0; i < at.size(); ++i) {
          const double m = at[i] + (upright ? (v.kind == "ex" ? grid->origin.y : grid->origin.x) : (v.kind == "plan" ? grid->origin.y : grid->origin.z));
          const double q = (m - (upright ? view.ox : view.oy)) / s;
          const double a = (from - (upright ? view.oy : view.ox)) / s - 10, b = (to - (upright ? view.oy : view.ox)) / s + 6;
          if (upright) {
            view.panel.line({q, a}, {q, b}, sheet::kAxis);
            view.panel.circle({q, b + 4}, 4, sheet::kDim);
            view.panel.text({q, b + 2.8}, names(given, i, letters), sheet::kText, 3);
          } else {
            view.panel.line({a, q}, {b, q}, sheet::kAxis);
            view.panel.circle({a - 4, q}, 4, sheet::kDim);
            view.panel.text({a - 4, q - 1.2}, names(given, i, letters), sheet::kText, 3);
          }
          paper.push_back(q);
        }
        for (std::size_t i = 0; i + 1 < at.size(); ++i) values.push_back(at[i + 1] - at[i]);
        if (paper.size() > 1) {
          const double edge = (from - (upright ? view.oy : view.ox)) / s;
          if (upright) view.panel.dimAcross(paper, values, edge - 4, edge - 9);
          else view.panel.dimUp(paper, values, edge - 4, edge - 14);
        }
      };
      if (v.kind == "plan") {
        lines(grid->x, grid->xNames, false, true, lo_y, hi_y);
        lines(grid->y, grid->yNames, true, false, lo_x, hi_x);
      } else {
        lines(v.kind == "ex" ? grid->y : grid->x, v.kind == "ex" ? grid->yNames : grid->xNames, v.kind == "ex", true, lo_y, hi_y);
        // Levels.
        for (std::size_t i = 0; i < grid->z.size(); ++i) {
          const double q = (grid->z[i] + grid->origin.z - view.oy) / s;
          const double a = -8, b = (hi_x - view.ox) / s + 6;
          view.panel.line({a, q}, {b, q}, sheet::kAxis);
          view.panel.text({a - 1, q + 0.8}, (grid->z[i] >= 0 ? "+" : "") + whole(grid->z[i]), sheet::kText, 2.5, 0, 1);
        }
      }
    }
    // Assembly marks along the members (parts in plans, one for each assembly).
    std::set<std::string> done;
    for (std::size_t i = 0; i < ids.size(); ++i) {
      const auto m = all.find(ids[i]);
      const PartData& p = *entityOf(doc, ids[i])->as<PartData>();
      if (m == all.end() || p.form != PartData::Beam) continue;
      const std::string mark = m->second.assembly.empty() ? p.profile : m->second.shownAssembly();
      const Point a = view.of(p.points.front()), b = view.of(p.points.back());
      const double len = std::hypot(b.x - a.x, b.y - a.y);
      Point mid{(a.x + b.x) / 2, (a.y + b.y) / 2};
      if (len < 2) {
        // A column seen from above: its mark goes clear of the section.
        const auto sec = sectionFor(p.profile);
        const double clear = (sec ? std::max(sec->h, sec->b) / 2 / s : 2) + 1;
        view.panel.text({mid.x + clear * 0.7, mid.y + clear}, mark, sheet::kText, 2.5, 0, -1, true);
        continue;
      }
      double angle = std::atan2(b.y - a.y, b.x - a.x) * 180 / 3.14159265358979323846;
      if (angle > 90.01) angle -= 180;
      if (angle < -89.99) angle += 180;
      const double rad = angle * 3.14159265358979323846 / 180;
      const double off = 1.6;
      mid = {mid.x - std::sin(rad) * off, mid.y + std::cos(rad) * off};
      view.panel.text(mid, mark, sheet::kText, 2.5, angle, 0, true);
      if (len > 45) {
        const Point under{mid.x + std::sin(rad) * (off + 4), mid.y - std::cos(rad) * (off + 4)};
        view.panel.text(under, p.profile, sheet::kText, 1.8, angle);
      }
    }
    out.front = std::move(view.panel);
    return out;
  };
  // The grid line by its label, as it is read on site; by its place when no line is there.
  auto onGrid = [&] {
    if (grid) {
      const auto& lines = v.kind == "ex" ? grid->x : grid->y;
      const auto& names = v.kind == "ex" ? grid->xNames : grid->yNames;
      const double zero = v.kind == "ex" ? grid->origin.x : grid->origin.y;
      for (std::size_t i = 0; i < lines.size() && i < names.size(); ++i)
        if (std::fabs(lines[i] + zero - v.at) < 1 && !names[i].empty()) return names[i];
    }
    return std::string(v.kind == "ex" ? "x=" : "y=") + whole(v.at);
  };
  std::string title = v.kind == "plan" ? "Plan at level " + whole(v.at) : v.kind == "3d" ? "3D view" : "Elevation on grid " + onGrid();
  auto withCaption = [&](double s) {
    Layout l = build(s);
    l.frontCaption = title;
    return l;
  };
  return settle(withCaption, {kA3, kA2, kA1, kA0}, {20, 25, 50, 75, 100, 150, 200, 250, 500}, 100, blockFor(doc, r, title), r);
}

std::uint64_t arrangementSignature(const Document& doc, const std::string& viewText) {
  const auto all = marksOf(doc);
  std::ostringstream os;
  for (ObjectId id : inView(doc, gaView(viewText))) {
    const Entity& e = *entityOf(doc, id);
    os << e.as<PartData>()->profile;
    for (const Vec3& p : e.as<PartData>()->points) os << " " << std::llround(p.x) << "," << std::llround(p.y) << "," << std::llround(p.z);
    const auto m = all.find(id);
    if (m != all.end()) os << m->second.assembly;
    os << ";";
  }
  return hashOf(os.str());
}

std::uint64_t madeFromNow(const Document& doc, const DrawingRecord& r, const std::map<ObjectId, Marks>& all, bool& present, bool& current) {
  present = false, current = true;
  if (r.type == 'W' || r.type == 'A') {
    for (auto& [id, m] : all) {
      if ((r.type == 'W' ? m.part : m.assembly) != r.mark) continue;
      const PartData& p = *entityOf(doc, id)->as<PartData>();
      current = current && (r.type == 'W' ? m.partCurrent : m.assemblyCurrent);
      present = true;
      if (r.type == 'W') return p.partMark.signature;
      return p.assemblyMark.signature;
    }
    return 0;
  }
  if (r.type == 'J') {
    const ObjectId joint = r.view.rfind("joint:", 0) == 0 ? ObjectId(std::stoull(r.view.substr(6))) : kNoObject;
    const Entity* e = entityOf(doc, joint);
    if (!e || !e->as<JointData>()) return 0;
    present = true;
    return hashOf(connectionKey(doc, joint));
  }
  present = !inView(doc, gaView(r.view)).empty();
  return present ? arrangementSignature(doc, r.view) : 0;
}

}  // namespace

const DrawingRecord* findDrawing(const Project& pr, int id) {
  for (const DrawingRecord& d : pr.drawings)
    if (d.id == id) return &d;
  return nullptr;
}

std::vector<int> createDrawings(Document& doc, char type, const std::vector<ObjectId>& only) {
  Project pr = project(doc);
  const auto all = marksOf(doc);
  const std::set<ObjectId> chosen(only.begin(), only.end());
  auto wanted = [&](ObjectId id) { return chosen.empty() || chosen.count(id); };
  std::vector<DrawingRecord> make;
  auto need = [&](const std::string& mark, const std::string& name, const std::string& view) {
    DrawingRecord d;
    d.type = type, d.mark = mark, d.name = name, d.view = view;
    for (const auto& m : make)
      if (m.mark == mark && m.view == view) return;
    make.push_back(std::move(d));
  };
  if (type == 'W' || type == 'A') {
    int unmarked = 0;
    for (auto& [id, m] : all) {
      if (!wanted(id)) continue;
      if (!(type == 'W' ? m.partCurrent : m.assemblyCurrent)) ++unmarked;
    }
    if (unmarked) throw std::runtime_error(std::to_string(unmarked) + " part(s) have no up to date mark. Number the model first (NumberModified).");
    for (auto& [id, m] : all)
      if (wanted(id)) need(type == 'W' ? m.part : m.assembly, entityOf(doc, id)->as<PartData>()->name, "");
    std::sort(make.begin(), make.end(), [](const DrawingRecord& a, const DrawingRecord& b) { return a.mark < b.mark; });
  } else if (type == 'J') {
    std::map<std::string, ObjectId> first;
    std::vector<std::string> order;
    for (ObjectId id : steelObjects(doc)) {
      const Entity& e = *entityOf(doc, id);
      const JointData* j = e.as<JointData>();
      if (!j) continue;
      bool picked = chosen.empty() || chosen.count(id);
      for (ObjectId in : j->inputs) picked = picked || chosen.count(in);
      if (!picked) continue;
      const std::string key = connectionKey(doc, id);
      if (first.emplace(key, id).second) order.push_back(key);
    }
    int n = 1;
    for (const std::string& key : order) {
      // The same connection keeps its number.
      std::string mark;
      for (const DrawingRecord& d : pr.drawings)
        if (d.type == 'J' && d.madeFrom == hashOf(key)) mark = d.mark;
      while (mark.empty()) {
        const std::string candidate = "CN" + std::to_string(n++);
        bool used = false;
        for (const DrawingRecord& d : pr.drawings) used = used || (d.type == 'J' && d.mark == candidate);
        if (!used) mark = candidate;
      }
      const JointData& j = *entityOf(doc, first[key])->as<JointData>();
      need(mark, j.name, "joint:" + std::to_string(first[key]));
    }
  } else if (type == 'G') {
    const GridData* grid = gridOf(doc);
    std::set<long long> levels;
    for (ObjectId id : partIds(doc)) {
      const PartData& p = *entityOf(doc, id)->as<PartData>();
      if (p.form == PartData::Beam && p.points.size() > 1 && std::fabs(p.points.front().z - p.points.back().z) < 100)
        levels.insert(std::llround(p.points.front().z));
    }
    int n = 1;
    auto add = [&](const std::string& name, const std::string& view) {
      if (inView(doc, gaView(view)).empty()) return;
      std::string mark;
      for (const DrawingRecord& d : pr.drawings)
        if (d.type == 'G' && d.view == view) mark = d.mark;
      while (mark.empty()) {
        const std::string candidate = "GA" + std::to_string(n++);
        bool used = false;
        for (const DrawingRecord& d : pr.drawings) used = used || (d.type == 'G' && d.mark == candidate);
        for (const DrawingRecord& d : make) used = used || d.mark == candidate;
        if (!used) mark = candidate;
      }
      need(mark, name, view);
    };
    for (long long z : levels) add("Plan", "plan:" + std::to_string(z));
    if (grid) {
      for (double x : grid->x) add("Elevation", "elevation:x:" + std::to_string(std::llround(x + grid->origin.x)));
      for (double y : grid->y) add("Elevation", "elevation:y:" + std::to_string(std::llround(y + grid->origin.y)));
    }
    add("3D view", "3d");
  } else {
    throw std::runtime_error("Drawing types are W (single part), A (assembly), J (connection) and G (general arrangement).");
  }
  if (make.empty()) throw std::runtime_error("There is nothing to draw.");
  int next = 1;
  for (const DrawingRecord& d : pr.drawings) next = std::max(next, d.id + 1);
  std::vector<int> ids;
  for (DrawingRecord& d : make) {
    bool present = false, current = false;
    d.madeFrom = madeFromNow(doc, d, all, present, current);
    DrawingRecord* old = nullptr;
    for (DrawingRecord& e : pr.drawings)
      if (e.type == d.type && e.mark == d.mark) old = &e;
    if (old) {
      // An issued sheet that now shows something else is no longer what was sent out: it keeps its
      // revision, and has to be issued again.
      if (!old->locked && old->issued && old->madeFrom != d.madeFrom) old->issued = false;
      if (!old->locked) old->madeFrom = d.madeFrom, old->view = d.view, old->name = d.name;
      ids.push_back(old->id);
    } else {
      d.id = next++;
      ids.push_back(d.id);
      pr.drawings.push_back(d);
    }
  }
  setProject(doc, pr);
  return ids;
}

void deleteDrawings(Document& doc, const std::vector<int>& ids) {
  Project pr = project(doc);
  const std::set<int> gone(ids.begin(), ids.end());
  std::erase_if(pr.drawings, [&](const DrawingRecord& d) { return gone.count(d.id) && !d.locked; });
  setProject(doc, pr);
}

void issueDrawings(Document& doc, const std::vector<int>& ids, const std::string& revision) {
  Project pr = project(doc);
  for (DrawingRecord& d : pr.drawings)
    if (ids.empty() || std::find(ids.begin(), ids.end(), d.id) != ids.end()) d.issued = true, d.revision = revision;
  setProject(doc, pr);
}

std::vector<std::string> drawingStates(const Document& doc, const std::vector<DrawingRecord>& records) {
  const auto all = marksOf(doc);
  std::vector<std::string> out;
  for (const DrawingRecord& r : records) {
    bool present = false, current = false;
    const std::uint64_t now = madeFromNow(doc, r, all, present, current);
    out.push_back(!present ? "No parts" : current && now == r.madeFrom ? "Up to date" : "Parts modified");
  }
  return out;
}

std::string drawingState(const Document& doc, const DrawingRecord& r) { return drawingStates(doc, {r}).front(); }

Sheet renderDrawing(const Document& doc, const DrawingRecord& r) {
  switch (r.type) {
    case 'W': return renderPart(doc, r);
    case 'A': return renderAssembly(doc, r);
    case 'J': return renderConnection(doc, r);
    default: return renderArrangement(doc, r);
  }
}

std::string drawingDxf(const layouts::Page& page) {
  std::ostringstream os;
  auto pair = [&](int code, const std::string& v) { os << code << "\n" << v << "\n"; };
  auto num = [&](int code, double v) { pair(code, fix(v, 3)); };
  pair(0, "SECTION"), pair(2, "TABLES"), pair(0, "TABLE"), pair(2, "LTYPE"), pair(70, "1");
  pair(0, "LTYPE"), pair(2, "CONTINUOUS"), pair(70, "0"), pair(3, "Solid"), pair(72, "65"), pair(73, "0"), num(40, 0);
  pair(0, "ENDTAB"), pair(0, "TABLE"), pair(2, "LAYER"), pair(70, "6");
  for (int l = sheet::kSeen; l <= sheet::kAxis; ++l)
    pair(0, "LAYER"), pair(2, sheet::layerName(l)), pair(70, "0"), pair(62, l == sheet::kHidden ? "8" : l == sheet::kDim ? "3" : "7"), pair(6, "CONTINUOUS");
  pair(0, "ENDTAB"), pair(0, "ENDSEC"), pair(0, "SECTION"), pair(2, "ENTITIES");
  for (const auto& g : page.groups)
    for (const auto& i : g.items) {
      const std::string layer = sheet::layerName(int(i.layer));
      if (i.kind == layouts::Item::Stroke) {
        for (const auto& path : i.paths) {
          const std::size_t n = path.size();
          for (std::size_t k = 0; k + 1 < n || (i.closed && k < n); ++k) {
            const auto &a = path[k], &b = path[(k + 1) % n];
            pair(0, "LINE"), pair(8, layer), num(10, a[0]), num(20, a[1]), num(11, b[0]), num(21, b[1]);
          }
        }
      } else if (i.kind == layouts::Item::Fill) {
        for (const auto& path : i.paths) {
          if (path.size() < 3) continue;
          pair(0, "SOLID"), pair(8, layer);
          for (int k = 0; k < 4; ++k) {
            const auto& p = path[std::size_t(std::min<int>(k, int(path.size()) - 1))];
            num(10 + k, p[0]), num(20 + k, p[1]);
          }
        }
      } else if (i.kind == layouts::Item::Text) {
        pair(0, "TEXT"), pair(8, layer), num(10, i.at[0]), num(20, i.at[1]), num(40, i.height), pair(1, i.text);
        num(50, i.angleDeg), pair(72, "1"), num(11, i.at[0]), num(21, i.at[1]);
      }
    }
  pair(0, "ENDSEC"), pair(0, "EOF");
  return os.str();
}

std::vector<std::string> exportDrawings(const Document& doc, const std::vector<int>& ids, const std::string& folder,
                                        const std::string& format) {
  namespace fs = std::filesystem;
  std::string fmt = format;
  for (char& c : fmt) c = char(std::tolower(static_cast<unsigned char>(c)));
  if (fmt != "pdf" && fmt != "dxf" && fmt != "svg" && fmt != "png") throw std::runtime_error("Drawings export as pdf, dxf, svg or png.");
  const Project pr = project(doc);
  std::vector<const DrawingRecord*> which;
  if (ids.empty())
    for (const auto& d : pr.drawings) which.push_back(&d);
  else
    for (int id : ids) {
      const DrawingRecord* d = findDrawing(pr, id);
      if (!d) throw std::runtime_error("There is no drawing " + std::to_string(id) + ".");
      which.push_back(d);
    }
  if (which.empty()) throw std::runtime_error("There are no drawings yet. SteelCreateDrawings makes them.");
  fs::create_directories(folder);
  std::map<LayerId, std::string> names;
  for (int l = sheet::kSeen; l <= sheet::kAxis; ++l) names[LayerId(l)] = sheet::layerName(l);
  std::vector<std::string> out;
  const Keep keep(doc);
  for (const DrawingRecord* d : which) {
    work::check();
    const Sheet s = renderDrawing(doc, *d);
    std::string name;
    for (unsigned char c : d->mark + (d->revision.empty() ? "" : "_" + d->revision))
      if (std::isalnum(c) || c == '-' || c == '_') name += char(c);
    name = std::string(1, d->type) + "_" + name;
    const fs::path file = fs::path(folder) / (name + "." + fmt);
    if (fmt == "png") {
      layouts::exportPages(doc, {s.page}, file.string());
      out.push_back(file.string());
      continue;
    }
    const std::string body = fmt == "pdf" ? layouts::pdf({s.page}, {}, names) : fmt == "dxf" ? drawingDxf(s.page) : layouts::svg(doc, s.page);
    std::ofstream f(file, std::ios::binary);
    f.write(body.data(), std::streamsize(body.size()));
    if (!f.good()) throw std::runtime_error("Could not write " + file.string());
    out.push_back(file.string());
  }
  return out;
}

}  // namespace ak::steel
