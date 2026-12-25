// Akriti core: drawing sheets, their layout, and vector PDF output.
#include <akriti/blocks.hpp>
#include <akriti/drafting.hpp>
#include <akriti/annotation.hpp>
#include <akriti/geometry.hpp>
#include <akriti/sheets.hpp>
#include <akriti/version.hpp>

#include "occt_util.hpp"

#include <BRepBuilderAPI_MakePolygon.hxx>
#include <TopoDS_Wire.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace ak::sheets {

using json = nlohmann::json;

namespace {

constexpr const char* kNote = "akriti.sheets";
constexpr const char* kTitlePrefix = "akriti.title.";

struct Basis {
  Vec3 dir, right, up;
};

Basis basisFor(const std::string& d) {
  Vec3 dir, up{0, 0, 1};
  if (d == "Top") dir = {0, 0, -1}, up = {0, 1, 0};
  else if (d == "Bottom") dir = {0, 0, 1}, up = {0, -1, 0};
  else if (d == "Front") dir = {0, 1, 0};
  else if (d == "Back") dir = {0, -1, 0};
  else if (d == "Right") dir = {-1, 0, 0};
  else if (d == "Left") dir = {1, 0, 0};
  else if (d == "Iso") dir = Vec3{-1, 1, -1}.normalized();
  else throw GeometryError("unknown view direction " + d);
  Basis b;
  b.dir = dir;
  b.right = dir.cross(up).normalized();
  b.up = b.right.cross(dir).normalized();
  return b;
}

std::string viewLabel(const std::string& d) {
  if (d == "Iso") return "ISOMETRIC VIEW";
  std::string s = d + " VIEW";
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::toupper(c)); });
  return s;
}

std::vector<ObjectPtr> viewObjects(const Document& doc, const std::vector<ObjectId>& ids) {
  std::vector<ObjectPtr> out;
  if (ids.empty()) {
    out = blocks::flat(doc, {});
  } else {
    for (auto id : ids)
      if (auto o = doc.get(id); o && doc.isVisible(*o, {})) {
        if (!o->block) out.push_back(o);
        else for (auto& m : blocks::drawn(doc, *o)) if (doc.isVisible(*m, {})) out.push_back(m);
      }
  }
  return out;
}

bool isModelGeometry(const Object& o) {
  auto k = o.kind();
  return !o.annotation && (k == GeomKind::Solid || k == GeomKind::PolySurface || k == GeomKind::Surface || k == GeomKind::Mesh);
}

// Is the object flat and facing the view (drawn in that view's plane)?
bool facesView(const Object& o, const Vec3& dir) {
  if (o.annotation) return std::abs(o.annotation->plane.normal().dot(dir)) > 0.999;
  BBox b = geom::boundingBox(o.shape);
  if (!b.valid()) return false;
  Vec3 s = b.size();
  double along = std::abs(s.x * dir.x) + std::abs(s.y * dir.y) + std::abs(s.z * dir.z);
  return along <= 1e-6 * std::max(1.0, s.length());
}

const double kStdScales[] = {1, 2, 2.5, 5, 10, 15, 20, 25, 50, 75, 100, 150, 200, 250, 500, 1000, 2000, 5000};

double pickScale(double needed) {
  for (double s : kStdScales)
    if (s >= needed - 1e-9) return s;
  return std::ceil(needed / 1000) * 1000;
}

std::string scaleText(double s) {
  std::ostringstream os;
  os << "1:" << s;
  return os.str();
}

// Model-space extents of objects seen from a direction (width, height) and the 3D box.
void extents(const std::vector<ObjectPtr>& objs, const Basis& b, const Vec3& c, double& w, double& h) {
  double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
  for (auto& o : objs) {
    BBox bb = geom::boundingBox(o->shape);
    if (!bb.valid()) continue;
    for (int i = 0; i < 8; ++i) {
      Vec3 p{i & 1 ? bb.max.x : bb.min.x, i & 2 ? bb.max.y : bb.min.y, i & 4 ? bb.max.z : bb.min.z};
      double u = (p - c).dot(b.right), v = (p - c).dot(b.up);
      u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
    }
  }
  w = u1 > u0 ? u1 - u0 : 0;
  h = v1 > v0 ? v1 - v0 : 0;
}

BBox modelBox(const std::vector<ObjectPtr>& objs) {
  BBox b;
  for (auto& o : objs) b.add(geom::boundingBox(o->shape));
  return b;
}

struct Frame {
  double x0, y0, x1, y1;      // inner border
  double tbx0, tby0, tbw, tbh; // title block
};

Frame frameOf(double w, double h) {
  Frame f;
  f.x0 = 20, f.y0 = 10, f.x1 = w - 10, f.y1 = h - 10;
  f.tbw = std::min(180.0, f.x1 - f.x0);
  f.tbh = 40;
  f.tbx0 = f.x1 - f.tbw;
  f.tby0 = f.y0;
  return f;
}

// ---- edges to paper polylines
void addEdges(Drawing& d, const TopoDS_Shape& s, const SheetView& v, const Basis& b, bool flat2D, double weight,
              bool dashed, const Color& col) {
  double defl = std::max(1e-7, 0.05 * v.scale);
  double cu = v.modelCentre.dot(b.right), cv = v.modelCentre.dot(b.up);
  auto toPaper = [&](const gp_Pnt& p, double& x, double& y) {
    double u, w;
    if (flat2D) {  // already projected: x along right, y along up, from the world origin
      u = p.X() - cu;
      w = p.Y() - cv;
    } else {
      Vec3 q{p.X(), p.Y(), p.Z()};
      u = (q - v.modelCentre).dot(b.right);
      w = (q - v.modelCentre).dot(b.up);
    }
    x = v.x + u / v.scale;
    y = v.y + w / v.scale;
  };
  for (TopExp_Explorer e(s, TopAbs_EDGE); e.More(); e.Next()) {
    const TopoDS_Edge& edge = TopoDS::Edge(e.Current());
    if (BRep_Tool::Degenerated(edge)) continue;
    BRepAdaptor_Curve c(edge);
    std::vector<gp_Pnt> pts;
    if (c.GetType() == GeomAbs_Line) {
      pts = {c.Value(c.FirstParameter()), c.Value(c.LastParameter())};
    } else {
      GCPnts_QuasiUniformDeflection q(c, defl);
      if (!q.IsDone()) continue;
      for (int i = 1; i <= q.NbPoints(); ++i) pts.push_back(q.Value(i));
    }
    for (std::size_t i = 1; i < pts.size(); ++i) {
      Line2 l;
      toPaper(pts[i - 1], l.x0, l.y0);
      toPaper(pts[i], l.x1, l.y1);
      l.weight = weight;
      l.dashed = dashed;
      l.color = col;
      d.lines.push_back(l);
    }
  }
}

void rect(Drawing& d, double x0, double y0, double x1, double y1, double w) {
  d.lines.push_back({x0, y0, x1, y0, w});
  d.lines.push_back({x1, y0, x1, y1, w});
  d.lines.push_back({x1, y1, x0, y1, w});
  d.lines.push_back({x0, y1, x0, y0, w});
}

void text(Drawing& d, double x, double y, double h, const std::string& s, int align = 0, bool bold = false,
          double ang = 0) {
  if (s.empty()) return;
  Text2 t;
  t.x = x, t.y = y, t.height = h, t.text = s, t.align = align, t.bold = bold, t.angleDeg = ang;
  d.texts.push_back(t);
}

std::string today() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof buf, "%d-%m-%Y", &tm);
  return buf;
}

// Helvetica advance widths (1/1000 em) for ASCII 32..126.
const short kHelv[95] = {278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556,
                         556, 556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556, 1015, 667, 667, 722, 722, 667,
                         611, 778, 722, 278, 500, 667, 556, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667,
                         667, 611, 278, 278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500,
                         222, 833, 556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584};

std::vector<unsigned> codepoints(const std::string& s) {
  std::vector<unsigned> out;
  for (std::size_t i = 0; i < s.size();) {
    unsigned char c = s[i];
    unsigned cp;
    int n;
    if (c < 0x80) cp = c, n = 1;
    else if ((c >> 5) == 6) cp = c & 0x1F, n = 2;
    else if ((c >> 4) == 14) cp = c & 0x0F, n = 3;
    else cp = c & 0x07, n = 4;
    for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    out.push_back(cp);
    i += n;
  }
  return out;
}

}  // namespace

double textWidth(const std::string& utf8, double height) {
  double w = 0;
  for (unsigned cp : codepoints(utf8)) {
    if (cp >= 32 && cp <= 126) w += kHelv[cp - 32];
    else if (cp == 0xD8) w += 778;  // Ø
    else if (cp == 0xB0) w += 400;  // °
    else w += 556;
  }
  return w / 1000.0 * height;
}

void paperSize(const std::string& paper, bool landscape, double& w, double& h) {
  static const std::map<std::string, std::pair<double, double>> sizes = {
      {"A4", {210, 297}}, {"A3", {297, 420}}, {"A2", {420, 594}}, {"A1", {594, 841}}, {"A0", {841, 1189}}};
  auto it = sizes.find(paper);
  if (it == sizes.end()) throw std::runtime_error("unknown paper size " + paper);
  w = landscape ? it->second.second : it->second.first;
  h = landscape ? it->second.first : it->second.second;
}

std::string dateToday() { return today(); }

std::vector<std::string> paperNames() { return {"A4", "A3", "A2", "A1", "A0"}; }

std::vector<std::string> titleFields() {
  return {"Company", "Project", "Client", "Title", "DrawingNo", "Revision", "DrawnBy", "CheckedBy", "Date", "Material"};
}

std::string titleValue(const Document& doc, const std::string& field) {
  auto& n = doc.state().notes;
  auto it = n.find(kTitlePrefix + field);
  return it == n.end() ? std::string() : it->second;
}

void setTitleValue(Document& doc, const std::string& field, const std::string& value) {
  doc.setNote(kTitlePrefix + field, value);
}

std::string unitWords(const Document& doc) {
  switch (doc.state().units) {
    case LengthUnit::Centimetre: return "CM";
    case LengthUnit::Metre: return "METRES";
    case LengthUnit::Inch: return "INCHES";
    case LengthUnit::Foot: return "FEET";
    default: return "MM";
  }
}

void scaleModel(Document& doc, double f) {
  auto all = load(doc);
  if (all.empty()) return;
  for (auto& s : all)
    for (auto& v : s.views) v.scale *= f, v.modelCentre = v.modelCentre * f;
  save(doc, all);
}

std::vector<Sheet> load(const Document& doc) {
  std::vector<Sheet> out;
  auto& n = doc.state().notes;
  auto it = n.find(kNote);
  if (it == n.end() || it->second.empty()) return out;
  json j = json::parse(it->second, nullptr, false);
  if (!j.is_array()) return out;
  for (auto& js : j) {
    Sheet s;
    s.name = js.value("name", "Sheet");
    s.paper = js.value("paper", "A3");
    s.landscape = js.value("landscape", true);
    s.projection = js.value("projection", "First");
    for (auto& jv : js.value("views", json::array())) {
      SheetView v;
      v.direction = jv.value("direction", "Top");
      v.scale = jv.value("scale", 10.0);
      v.x = jv.value("x", 0.0);
      v.y = jv.value("y", 0.0);
      auto c = jv.value("centre", std::vector<double>{0, 0, 0});
      if (c.size() == 3) v.modelCentre = {c[0], c[1], c[2]};
      v.objects = jv.value("objects", std::vector<ObjectId>{});
      v.hiddenLines = jv.value("hidden", true);
      v.label = jv.value("label", "");
      s.views.push_back(v);
    }
    out.push_back(s);
  }
  return out;
}

void save(Document& doc, const std::vector<Sheet>& sheets) {
  json j = json::array();
  for (auto& s : sheets) {
    json js = {{"name", s.name}, {"paper", s.paper}, {"landscape", s.landscape}, {"projection", s.projection}};
    js["views"] = json::array();
    for (auto& v : s.views)
      js["views"].push_back({{"direction", v.direction},
                             {"scale", v.scale},
                             {"x", v.x},
                             {"y", v.y},
                             {"centre", {v.modelCentre.x, v.modelCentre.y, v.modelCentre.z}},
                             {"objects", v.objects},
                             {"hidden", v.hiddenLines},
                             {"label", v.label}});
    j.push_back(js);
  }
  doc.setNote(kNote, j.dump());
}

void layout(Sheet& sheet, const Document& doc, const std::vector<ObjectId>& ids, const std::string& views) {
  auto objs = viewObjects(doc, ids);
  if (objs.empty()) throw GeometryError("nothing to draw: the model has no visible objects");
  double W, H;
  paperSize(sheet.paper, sheet.landscape, W, H);
  Frame f = frameOf(W, H);
  // Views go above the title block band.
  double rx0 = f.x0, rx1 = f.x1, ry0 = f.tby0 + f.tbh + 8, ry1 = f.y1;
  double RW = rx1 - rx0, RH = ry1 - ry0;
  const double g = 22;  // room between views for dimensions and labels
  BBox box = modelBox(objs);
  Vec3 C = box.center();
  sheet.views.clear();
  // Usual scales are of real sizes; a view keeps units of the model for one mm of paper.
  const double unitMm = unitToMm(doc.state().units);
  auto pickScale = [&](double needed) { return sheets::pickScale(needed * unitMm) / unitMm; };
  auto mk = [&](const std::string& d, double x, double y, double scale) {
    SheetView v;
    v.direction = d;
    v.scale = scale;
    v.x = x, v.y = y;
    v.modelCentre = C;
    v.objects = ids;
    v.label = viewLabel(d);
    return v;
  };
  if (views != "Standard") {
    Basis b = basisFor(views);
    double w, h;
    extents(objs, b, C, w, h);
    double s = pickScale(std::max({w / std::max(1.0, RW - 2 * g), h / std::max(1.0, RH - 2 * g), 1e-9}));
    sheet.views.push_back(mk(views, rx0 + RW / 2, ry0 + RH / 2, s));
    return;
  }
  Vec3 E = box.size();
  double ex = E.x, ey = E.y, ez = E.z;
  double s = pickScale(std::max({(ex + ey) / std::max(1.0, RW - 3 * g), (ez + ey) / std::max(1.0, RH - 3 * g), 1e-9}));
  double bw = (ex + ey) / s + g, bh = (ez + ey) / s + g;
  double bx0 = rx0 + (RW - bw) / 2, byTop = ry1 - (RH - bh) / 2;
  bool first = sheet.projection != "Third";
  double fx = bx0 + ex / (2 * s);
  double fy = first ? byTop - ez / (2 * s) : byTop - ey / s - g - ez / (2 * s);
  double ty = first ? fy - ez / (2 * s) - g - ey / (2 * s) : byTop - ey / (2 * s);
  double sx = fx + ex / (2 * s) + g + ey / (2 * s);
  sheet.views.push_back(mk("Front", fx, fy, s));
  sheet.views.push_back(mk("Top", fx, ty, s));
  sheet.views.push_back(mk(first ? "Left" : "Right", sx, fy, s));
  // Iso in the free corner, if there is room.
  double cx0 = fx + ex / (2 * s) + g, cx1 = rx1;
  double cy0 = first ? ry0 : fy + ez / (2 * s) + g;
  double cy1 = first ? fy - ez / (2 * s) - g : ry1;
  if (cx1 - cx0 > 40 && cy1 - cy0 > 40) {
    Basis b = basisFor("Iso");
    double w, h;
    extents(objs, b, C, w, h);
    double si = pickScale(std::max({w / ((cx1 - cx0) * 0.85), h / ((cy1 - cy0 - 12) * 0.85), 1e-9}));
    sheet.views.push_back(mk("Iso", (cx0 + cx1) / 2, (cy0 + cy1) / 2 + 6, si));
  }
}

Drawing draw(const Document& doc, const Sheet& sheet, int number, int count) {
  Drawing d;
  const double unitMm = unitToMm(doc.state().units);
  auto scaleText = [&](double s) { return sheets::scaleText(s * unitMm); };
  paperSize(sheet.paper, sheet.landscape, d.width, d.height);
  Frame f = frameOf(d.width, d.height);
  rect(d, f.x0, f.y0, f.x1, f.y1, 0.5);

  bool oneScale = true;
  for (auto& v : sheet.views)
    if (std::abs(v.scale - sheet.views.front().scale) > 1e-9) oneScale = false;

  for (auto& v : sheet.views) {
    Basis b = basisFor(v.direction);
    auto objs = viewObjects(doc, v.objects);
    std::vector<TopoDS_Shape> solids;
    double minY = 1e300;
    std::size_t firstLine = d.lines.size();
    for (auto& o : objs) {
      if (isModelGeometry(*o)) {
        solids.push_back(o->shape);
        continue;
      }
      bool drafting = o->annotation || (o->drafting && !o->drafting->hatch.empty());
      if (drafting && !facesView(*o, b.dir)) continue;
      if (o->kind() == GeomKind::Point && !o->annotation) continue;
      double wgt = o->annotation ? 0.18 : (o->drafting && !o->drafting->hatch.empty()) ? 0.13 : 0.25;
      addEdges(d, o->shape, v, b, false, wgt, false, Color{0, 0, 0});
      if (!o->annotation) continue;
      const Annotation& a = *o->annotation;
      for (auto& f : a.fills) {
        if (f.mask) continue;
        BRepBuilderAPI_MakePolygon poly;
        for (auto& p : f.loop) poly.Add(occ::P(p));
        poly.Close();
        if (poly.IsDone()) addEdges(d, poly.Wire(), v, b, false, wgt, false, Color{0, 0, 0});
      }
      for (auto& run : a.runs) {
        Text2 t;
        Vec3 rel = run.at - run.dir * (annotation::textWidth(a, run.text) * run.height * 0.5 * run.align) - v.modelCentre;
        t.x = v.x + rel.dot(b.right) / v.scale;
        t.y = v.y + rel.dot(b.up) / v.scale;
        t.height = run.height / v.scale;
        t.angleDeg = std::atan2(run.dir.dot(b.up), run.dir.dot(b.right)) * 180 / M_PI;
        t.text = run.text;
        t.align = 1;
        d.texts.push_back(t);
      }
    }
    if (!solids.empty()) {
      geom::Make2DResult r;
      try {
        r = geom::make2D(solids, b.dir, b.up, true);
      } catch (...) {
        r = geom::make2D(solids, b.dir, b.up, false);
      }
      addEdges(d, r.visible, v, b, true, 0.35, false, Color{0, 0, 0});
      if (v.hiddenLines && v.direction != "Iso") addEdges(d, r.hidden, v, b, true, 0.18, true, Color{0, 0, 0});
    }
    for (std::size_t i = firstLine; i < d.lines.size(); ++i) minY = std::min({minY, d.lines[i].y0, d.lines[i].y1});
    if (minY > 1e299) minY = v.y;
    double ly = minY - 7;
    text(d, v.x, ly, 3.5, v.label.empty() ? viewLabel(v.direction) : v.label, 1, true);
    if (!oneScale || v.direction == "Iso") text(d, v.x, ly - 5, 2.5, "SCALE " + scaleText(v.scale), 1);
  }

  // Title block: five rows.
  double x0 = f.tbx0, y0 = f.tby0, w = f.tbw;
  double rows[] = {8, 8, 10, 7, 7};  // from the top: company, project|client, title, numbers, people
  double yTop = y0 + f.tbh;
  rect(d, x0, y0, x0 + w, yTop, 0.5);
  auto field = [&](const std::string& k) { return titleValue(doc, k); };
  // A long value is written smaller rather than out of its cell.
  auto fitted = [](const std::string& s, double h, double room) { return std::max(h * 0.4, std::min(h, h * room / std::max(textWidth(s, h), 1e-9))); };
  auto cell = [&](double cx0, double cy0, double cw, double ch, const std::string& label, const std::string& value,
                  double vh) {
    vh = fitted(value, vh, cw - 4);
    rect(d, cx0, cy0, cx0 + cw, cy0 + ch, 0.25);
    text(d, cx0 + 1.2, cy0 + ch - 2.2, 1.6, label);
    double vy = cy0 + std::max(1.2, (ch - 2.6 - vh) / 2 + 0.3);
    text(d, cx0 + 2, vy, vh, value);
  };
  double y = yTop;
  y -= rows[0];
  rect(d, x0, y, x0 + w, y + rows[0], 0.25);
  text(d, x0 + w / 2, y + 2.4, fitted(field("Company"), 3.5, w - 4), field("Company"), 1, true);
  y -= rows[1];
  cell(x0, y, w * 0.62, rows[1], "PROJECT", field("Project"), 2.8);
  cell(x0 + w * 0.62, y, w * 0.38, rows[1], "CLIENT", field("Client"), 2.8);
  y -= rows[2];
  cell(x0, y, w, rows[2], "DRAWING TITLE", field("Title"), 4.2);
  y -= rows[3];
  double c4 = w / 4;
  std::string scale = sheet.views.empty() ? "-" : oneScale ? scaleText(sheet.views.front().scale) : "AS SHOWN";
  cell(x0, y, c4, rows[3], "DRAWING NO.", field("DrawingNo"), 2.5);
  cell(x0 + c4, y, c4, rows[3], "SCALE", scale, 2.5);
  cell(x0 + 2 * c4, y, c4, rows[3], "SHEET", std::to_string(number) + " OF " + std::to_string(count), 2.5);
  cell(x0 + 3 * c4, y, c4, rows[3], "REVISION", field("Revision").empty() ? "0" : field("Revision"), 2.5);
  y -= rows[4];
  cell(x0, y, c4, rows[4], "DRAWN", field("DrawnBy"), 2.5);
  cell(x0 + c4, y, c4, rows[4], "CHECKED", field("CheckedBy"), 2.5);
  cell(x0 + 2 * c4, y, c4, rows[4], "DATE", field("Date"), 2.5);
  cell(x0 + 3 * c4, y, c4, rows[4], "MATERIAL", field("Material"), 2.5);
  text(d, x0, yTop + 2, 2.2,
       std::string(sheet.projection == "Third" ? "THIRD" : "FIRST") + " ANGLE PROJECTION   ALL DIMENSIONS IN " + unitWords(doc), 0);
  text(d, f.x0 + 1, f.y0 - 5, 2.0, "Drawn with " AK_APP_NAME " " + version(), 0);
  return d;
}

// ---------------------------------------------------------------- PDF
std::vector<layouts::Page> pages(const Document& doc, const std::vector<Sheet>& sheets) {
  using layouts::Item;
  std::vector<layouts::Page> out;
  for (std::size_t i = 0; i < sheets.size(); ++i) {
    const Drawing d = draw(doc, sheets[i], int(i) + 1, int(sheets.size()));
    layouts::Page p;
    p.name = sheets[i].name, p.width = d.width, p.height = d.height;
    layouts::Group g;
    // Lines by pen, so that state changes stay few.
    std::map<std::tuple<double, bool, std::uint32_t>, Item> pens;
    for (auto& l : d.lines) {
      Item& it = pens[{l.weight, l.dashed, (std::uint32_t(l.color.r) << 16) | (std::uint32_t(l.color.g) << 8) | l.color.b}];
      it.pen = {l.weight, l.color};
      if (l.dashed) it.dashes = {2, 1};
      it.paths.push_back({{l.x0, l.y0}, {l.x1, l.y1}});
    }
    for (auto& [pen, it] : pens) g.items.push_back(std::move(it));
    for (auto& t : d.texts) {
      const double a = t.angleDeg * M_PI / 180, half = textWidth(t.text, t.height) / 2, along = t.align == 1 ? 0 : t.align == 2 ? -half : half;
      Item it;
      it.kind = Item::Text, it.text = t.text, it.height = t.height * 0.718, it.angleDeg = t.angleDeg, it.bold = t.bold;
      it.at = {t.x + std::cos(a) * along, t.y + std::sin(a) * along};
      g.items.push_back(std::move(it));
    }
    p.groups.push_back(std::move(g));
    out.push_back(std::move(p));
  }
  return out;
}

void exportPdf(const Document& doc, const std::vector<Sheet>& sheets, const std::string& path) {
  if (sheets.empty()) throw std::runtime_error("there are no sheets to export");
  layouts::PrintOptions o;
  o.compress = false;
  layouts::savePdf(doc, pages(doc, sheets), path, o);
}

void exportPdfQuick(const Document& doc, const std::string& path) {
  Sheet s;
  s.name = "Top view";
  layout(s, doc, {}, "Top");
  exportPdf(doc, {s}, path);
}

}  // namespace ak::sheets
