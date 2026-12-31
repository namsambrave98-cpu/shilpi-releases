#include <akriti/steel/picture.hpp>

#include <akriti/commands.hpp>
#include <akriti/steel/component.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/steel.hpp>

#include <akriti/parts/light.hpp>

#include "drawing_view.hpp"

#include <algorithm>
#include <cmath>

namespace ak::steel {

std::string dialogTab(const std::string& fieldTab, const std::string& key) {
  if (key.find("stiffener") != std::string::npos) return "Stiffeners";
  if (key == "standard") return "Bolts";
  return fieldTab;
}

std::vector<std::string> pictureSample(int number) {
  const std::string column = "SteelColumn Profile=ISMB300 Top=900 Bottom=0 0,0,0 enter";
  const std::string beam = "SteelBeam Profile=ISMB250 Depth=Behind 0,0,650 550,0,650";
  const std::string main = "SteelBeam Profile=ISMB400 Depth=Behind 0,-220,600 0,220,600";
  const std::string side = "SteelBeam Profile=ISMB250 Depth=Behind 0,0,600 380,0,600";
  const std::string n = std::to_string(number);
  switch (number) {
    case 144: return {column, beam, "SteelConnect 144 #1 #2"};
    case 146:
    case 141: return {main, side, "SteelConnect " + n + " #1 #2"};
    case 142:
    case 143: return {main, side, "SteelBeam Profile=ISMB250 Depth=Behind 0,0,600 -380,0,600", "SteelConnect " + n + " #1 #2 #3 enter"};
    case 77: return {"SteelBeam Profile=ISMB300 -420,0,0 0,0,0", "SteelBeam Profile=ISMB300 0,0,0 420,0,0", "SteelConnect 77 #1 #2"};
    case 14:
    case 106:
      return {"SteelBeam Profile=ISMB300 Depth=Behind -600,0,0 0,0,120", "SteelBeam Profile=ISMB300 Depth=Behind 0,0,120 600,0,0",
              "SteelConnect " + n + " #1 #2"};
    case 42: return {"SteelColumn Profile=ISMB300 Top=600 Bottom=0 0,0,0 enter", "SteelColumn Profile=ISMB300 Top=1200 Bottom=600 0,0,0 enter",
                     "SteelConnect 42 #1 #2"};
    case 40: return {"SteelColumn Profile=ISMB400 Top=1300 Bottom=0 0,0,0 enter", "SteelBeam Profile=ISMB300 Depth=Behind 0,0,1100 1600,0,1270",
                     "SteelConnect 40 #1 #2"};
    case 10:
    case 11: return {"SteelColumn Profile=ISMB300 Top=1400 Bottom=0 0,0,0 enter", "SteelBrace Profile=ISA75X75X8 0,0,300 900,0,1200",
                     "SteelConnect " + n + " #1 #2 enter"};
    case 20: return {"SteelColumn Profile=ISMB300 Top=1400 Bottom=0 0,0,0 enter", "SteelBrace Profile=CHS88.9X4 0,0,300 900,0,1200",
                     "SteelConnect 20 #1 #2 enter"};
    case 1004: return {"SteelColumn Profile=ISMB300 Top=600 Bottom=0 0,0,0 enter", "SteelDetail 1004 #1 0,0,0"};
    case 1002: return {"SteelColumn Profile=ISMB300 Top=600 Bottom=0 0,0,0 enter", "SteelDetail 1002 #1 0,0,600"};
    case 1003: return {"SteelColumn Profile=ISMB300 Top=600 Bottom=0 0,0,0 enter", "SteelDetail 1003 #1 0,0,300"};
    default: return {};
  }
}

namespace {

struct Anchor {
  Vec3 from, to;
  bool dimension = false;
};

struct Found {
  std::vector<std::pair<Entity, std::string>> plates;   // made parts, by key
  std::vector<Vec3> bolts, welds;
  std::vector<std::pair<Vec3, Vec3>> runs;              // weld runs
  std::vector<Vec3> notches;
  Vec3 middle{0, 0, 0};
};

// The corners of a plate made by the component, and its thickness direction.
struct PlateBox {
  Vec3 centre, x, y, z;
  double w = 0, h = 0, t = 0;
};
std::optional<PlateBox> boxOf(const Entity& e) {
  const std::vector<Placed> placed = placedParts(e);
  if (placed.empty()) return std::nullopt;
  const Mesh m = parts::lightMesh(placed.front().part, 8);
  if (m.v.empty()) return std::nullopt;
  const parts::Frame& f = placed.front().frame;
  // Across the model: the plate's extents along the model axes its own frame is closest to.
  Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
  for (const Vec3& v : m.v) {
    const Vec3 p = f.point(v);
    lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
    hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
  }
  PlateBox b;
  b.centre = (lo + hi) * 0.5;
  const Vec3 size = hi - lo;
  const double s[3] = {size.x, size.y, size.z};
  const Vec3 axis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  const int thin = s[0] <= s[1] && s[0] <= s[2] ? 0 : s[1] <= s[2] ? 1 : 2;
  const int up = thin == 2 ? 1 : 2, across = 3 - thin - up;
  b.z = axis[thin], b.t = s[thin], b.y = axis[up], b.h = s[up], b.x = axis[across], b.w = s[across];
  return b;
}

Anchor anchorFor(const std::string& key, const Found& f) {
  // The plate the sizes are of: the first that is not a stiffener, else any.
  std::optional<PlateBox> plate, stiffener;
  for (const auto& [e, k] : f.plates) {
    const bool stiff = k.find("stiffener") != std::string::npos;
    if (stiff && !stiffener) stiffener = boxOf(e);
    if (!stiff && !plate) plate = boxOf(e);
  }
  if (!plate) plate = stiffener;
  Anchor a{f.middle, f.middle, false};
  auto span = [&](const Vec3& centre, const Vec3& axis, double length, const Vec3& shift) {
    return Anchor{centre + shift - axis * (length / 2), centre + shift + axis * (length / 2), true};
  };
  auto boltPair = [&](int axisOf, Anchor& out) {   // two neighbouring bolts that differ along one model axis
    auto part = [&](const Vec3& v) { return axisOf == 0 ? v.x : axisOf == 1 ? v.y : v.z; };
    double best = 1e300;
    for (const Vec3& p : f.bolts)
      for (const Vec3& q : f.bolts) {
        const double along = part(q) - part(p), off = (q - p).length() - along;
        if (along > 5 && off < 1 && along < best) best = along, out = {p, q, true};
      }
    return best < 1e300;
  };
  const bool boltsThere = !f.bolts.empty();
  if (key == "tp" && plate) return span(plate->centre, plate->z, std::max(plate->t, 1.0), plate->y * (plate->h / 2));
  if ((key == "b" || key == "l" || key == "overhang") && plate) {
    if (key == "l") return span(plate->centre, plate->y, plate->h, plate->x * (-plate->w / 2));
    return span(plate->centre, plate->x, plate->w, plate->y * (-plate->h / 2));
  }
  if (key == "h" && plate) return span(plate->centre, plate->y, plate->h, plate->x * (plate->w / 2));
  if (boltsThere) {
    Anchor pair;
    if ((key == "gauge" || key == "gaugeWeb" || key == "gaugeMain") && (boltPair(1, pair) || boltPair(0, pair))) return pair;
    if ((key == "pitch" || key == "rows") && boltPair(2, pair)) return pair;
    if (key == "pitchx" && boltPair(0, pair)) return pair;
    const Vec3 top = *std::max_element(f.bolts.begin(), f.bolts.end(), [](const Vec3& p, const Vec3& q) { return p.z < q.z; });
    if ((key == "edge" || key == "e1") && plate) return Anchor{top, {top.x, top.y, plate->centre.z + plate->h / 2}, true};
    if (key == "d" || key == "standard" || key == "tolerance" || key == "boltAt" || key == "bolts" || key == "anchors" || key == "cols")
      return Anchor{top, top, false};
    if (key == "endDistance") return Anchor{top, top + Vec3{-40, 0, 0}, true};
  }
  if (!f.welds.empty() && (key == "weld" || key == "braceWeld")) {
    const Vec3 p = key == "braceWeld" ? f.welds.back() : f.welds.front();
    return Anchor{p, p, false};
  }
  if (key == "weldLength" && !f.runs.empty()) return Anchor{f.runs.back().first, f.runs.back().second, true};
  if (key == "notchClearance" && !f.notches.empty()) return Anchor{f.notches.front(), f.notches.front(), false};
  if (key.find("stiffener") != std::string::npos && stiffener) return Anchor{stiffener->centre, stiffener->centre, false};
  for (const auto& [e, k] : f.plates) {
    const auto b = boxOf(e);
    if (!b) continue;
    if (key == "length" && k.find("haunch") != std::string::npos) return span(b->centre, b->x, b->w, b->y * (-b->h / 2));
    if (key == "depth" && k.find("haunch") != std::string::npos) return span(b->centre, b->y, b->h, b->x * (b->w / 2));
    if ((key == "tw" || key == "tf") && k.find("haunch") != std::string::npos) return Anchor{b->centre, b->centre, false};
  }
  if (plate) return Anchor{plate->centre, plate->centre, false};
  return a;
}

struct Solved {
  Document doc;
  ObjectId joint = kNoObject;
};

}  // namespace

std::vector<Picture> pictures(int number) {
  const ComponentDef* def = componentByNumber(number);
  const std::vector<std::string> sample = pictureSample(number);
  if (!def || sample.empty()) return {};
  Solved s;
  for (const std::string& line : sample) CommandSession::runLine(s.doc, line);
  Found found;
  std::vector<view::Solid> solids;
  std::vector<PictureLine::Role> roles;
  Vec3 sum{0, 0, 0};
  int counted = 0;
  for (ObjectId id : steelObjects(s.doc))
    if (entityOf(s.doc, id)->as<JointData>()) s.joint = id;
  if (s.joint == kNoObject) return {};
  for (ObjectId id : steelObjects(s.doc)) {
    const Entity& e = *entityOf(s.doc, id);
    const bool made = e.owner == s.joint;
    view::Solid solid;
    solid.piece = int(solids.size());
    auto take = [&](const Mesh& m, const auto& place) {
      for (const auto& f : m.f) {
        const Vec3 a = place(m.v[std::size_t(f.a)]), b = place(m.v[std::size_t(f.b)]), c = place(m.v[std::size_t(f.c)]);
        solid.tris.push_back({a, b, c});
        if (f.d >= 0 && f.d != f.c) solid.tris.push_back({a, c, place(m.v[std::size_t(f.d)])});
      }
    };
    if (const PartData* p = e.as<PartData>()) {
      for (const Placed& one : placedParts(e)) take(parts::lightMesh(one.part, 16), [&](const Vec3& v) { return one.frame.point(v); });
      if (made) found.plates.push_back({e, e.key});
      else
        for (const Cut& c : p->cuts)
          if (c.key.rfind("notch", 0) == 0 && c.cut.kind == parts::Cut::Prism)
            for (const Placed& one : placedParts(e))
              for (const parts::Cut& k : one.part.cuts)
                if (k.kind == parts::Cut::Prism && !k.outline.empty()) found.notches.push_back(one.frame.point(k.outline.front()));
      roles.push_back(made ? PictureLine::Role::Made : PictureLine::Role::Existing);
    } else if (e.as<BoltData>()) {
      found.bolts.insert(found.bolts.end(), e.boltAt.begin(), e.boltAt.end());
      for (const Vec3& p : e.boltAt) sum += p, ++counted;
      const TopoDS_Shape shape = displayShape(e, 8);
      if (!shape.IsNull()) take(*mesh::of(shape), [](const Vec3& v) { return v; });
      roles.push_back(PictureLine::Role::Bolt);
    } else if (const WeldData* w = e.as<WeldData>()) {
      for (const auto& [a, b] : w->path) found.welds.push_back((a + b) * 0.5), found.runs.push_back({a, b});
      const TopoDS_Shape shape = displayShape(e, 8);
      if (!shape.IsNull()) take(*mesh::of(shape), [](const Vec3& v) { return v; });
      roles.push_back(PictureLine::Role::Weld);
    } else {
      continue;
    }
    solids.push_back(std::move(solid));
  }
  for (const auto& [e, key] : found.plates)
    if (const auto b = boxOf(e)) sum += b->centre, ++counted;
  found.middle = counted ? sum * (1.0 / counted) : Vec3{0, 0, 0};

  // Two views side by side: from the front, and along the member that comes in (from above for
  // a splice or a base).
  const bool above = number == 77 || number == 1004 || number == 1002 || number == 1003;
  const view::Camera cams[2] = {{{1, 0, 0}, {0, 0, 1}}, above ? view::Camera{{1, 0, 0}, {0, 1, 0}} : view::Camera{{0, 1, 0}, {0, 0, 1}}};
  const view::Drawn drawn[2] = {view::draw(solids, cams[0], true), view::draw(solids, cams[1], true)};
  if (drawn[0].empty() || drawn[1].empty()) return {};
  const double w0 = drawn[0].hi.x - drawn[0].lo.x, h0 = drawn[0].hi.y - drawn[0].lo.y;
  const double w1 = drawn[1].hi.x - drawn[1].lo.x, h1 = drawn[1].hi.y - drawn[1].lo.y;
  const double left = kPictureBoxWidth + 16, inner = kPictureWidth - 2 * left, gap = 24;
  const double scale = std::min((inner - gap) / std::max(1.0, w0 + w1), (kPictureHeight - 40) / std::max(1.0, std::max(h0, h1)));
  const double used = (w0 + w1) * scale + gap;
  const double ox[2] = {left + (inner - used) / 2, left + (inner - used) / 2 + w0 * scale + gap};
  const double hs[2] = {h0, h1};
  auto put = [&](int v, const view::Flat& f, double& x, double& y) {
    x = ox[v] + (f.x - drawn[v].lo.x) * scale;
    y = (kPictureHeight + hs[v] * scale) / 2 - (f.y - drawn[v].lo.y) * scale;
  };
  std::vector<PictureLine> lines;
  for (int v = 0; v < 2; ++v) {
    auto add = [&](const view::Line& l, bool hidden) {
      PictureLine p;
      put(v, l.a, p.x0, p.y0), put(v, l.b, p.x1, p.y1);
      p.role = hidden ? PictureLine::Role::Hidden
                      : l.piece >= 0 && l.piece < int(roles.size()) ? roles[std::size_t(l.piece)] : PictureLine::Role::Existing;
      lines.push_back(p);
    };
    for (const auto& l : drawn[v].hidden) add(l, true);
    for (const auto& l : drawn[v].seen) add(l, false);
  }

  std::vector<std::string> tabs{"Picture"};
  std::map<std::string, std::vector<PictureField>> byTab;
  for (const Field& field : def->fields) {
    const std::string tab = dialogTab(field.tab, field.key);
    const Anchor a = anchorFor(field.key, found);
    PictureField p;
    p.key = field.key;
    // The view that shows the distance longest; the front one for a point.
    int v = 0;
    if (a.dimension) {
      const view::Flat f0 = cams[0].flat(a.to - a.from), f1 = cams[1].flat(a.to - a.from);
      v = std::hypot(f1.x, f1.y) > std::hypot(f0.x, f0.y) + 1e-6 ? 1 : 0;
    }
    put(v, cams[v].flat(a.from), p.x0, p.y0);
    put(v, cams[v].flat(a.to), p.x1, p.y1);
    p.dimension = a.dimension && std::hypot(p.x1 - p.x0, p.y1 - p.y0) > 2;
    byTab[tab].push_back(p);
    if (a.dimension) byTab["Picture"].push_back(p);
    if (tab != "Picture" && std::find(tabs.begin(), tabs.end(), tab) == tabs.end()) tabs.push_back(tab);
  }
  // The tabs in the order Tekla users know them: the shear plate and the clip angle open on their bolts.
  const std::vector<std::string> kOrder =
      number == 146 || number == 141 || number == 143
          ? std::vector<std::string>{"Bolts", "Picture", "Parts", "Plates", "Stiffeners", "Haunch", "Notch", "Welds"}
          : std::vector<std::string>{"Picture", "Parts", "Plates", "Stiffeners", "Haunch", "Bolts", "Notch", "Welds"};
  std::stable_sort(tabs.begin(), tabs.end(), [&](const std::string& a, const std::string& b) {
    return std::find(kOrder.begin(), kOrder.end(), a) < std::find(kOrder.begin(), kOrder.end(), b);
  });
  // Boxes in a column each side, in the order of what they point at, never one over another.
  std::vector<Picture> out;
  for (const std::string& tab : tabs) {
    Picture pic;
    pic.tab = tab;
    pic.lines = lines;
    pic.fields = byTab[tab];
    std::vector<PictureField*> order;
    for (PictureField& f : pic.fields) order.push_back(&f);
    auto at = [](const PictureField* f) { return std::make_pair((f->y0 + f->y1) / 2, (f->x0 + f->x1) / 2); };
    std::sort(order.begin(), order.end(), [&](const PictureField* a, const PictureField* b) { return (a->x0 + a->x1) < (b->x0 + b->x1); });
    const std::size_t half = order.size() / 2;
    std::vector<PictureField*> side[2] = {{order.begin(), order.begin() + std::ptrdiff_t(half)}, {order.begin() + std::ptrdiff_t(half), order.end()}};
    for (int k = 0; k < 2; ++k) {
      std::sort(side[k].begin(), side[k].end(), [&](const PictureField* a, const PictureField* b) { return at(a) < at(b); });
      const double step = kPictureBoxHeight + 20;   // room for the field's name over its box
      double y = 0;
      for (std::size_t i = 0; i < side[k].size(); ++i) {
        const double want = at(side[k][i]).first - kPictureBoxHeight / 2;
        const double latest = kPictureHeight - step * double(side[k].size() - i);
        y = std::clamp(want, std::max(y, 18.0), std::max(18.0, latest + 16));
        y = std::max(y, i ? side[k][i - 1]->by + step : 18.0);
        side[k][i]->bx = k ? kPictureWidth - kPictureBoxWidth - 4 : 4;
        side[k][i]->by = y;
      }
    }
    out.push_back(std::move(pic));
  }
  return out;
}

}  // namespace ak::steel
