#include <akriti/annotation.hpp>
#include <akriti/draft/db.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layouts.hpp>
#include <akriti/sheet_templates.hpp>
#include <akriti/sheets.hpp>

#include "occt_util.hpp"

#include <nlohmann/json.hpp>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace ak::sheets::templates {

namespace {

using json = nlohmann::json;

std::uint32_t colorOf(const json& e) {
  const std::string s = e.value("color", "");
  if (s.size() != 7 || s[0] != '#') return 0;
  return std::uint32_t(std::stoul(s.substr(1), nullptr, 16));
}

// ---- the plain templates that come with the program

std::string cells(const std::vector<std::string>& v) {
  std::string s;
  for (std::size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + v[i];
  return s;
}
std::string num(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%g", v);
  return b;
}
std::string line(double x0, double y0, double x1, double y1, double w = 0.18, const char* from = nullptr) {
  return "{\"line\":[" + num(x0) + "," + num(y0) + "," + num(x1) + "," + num(y1) + "],\"w\":" + num(w) + (from ? std::string(",\"from\":\"") + from + "\"" : "") + "}";
}
std::string words(const std::string& t, double x, double y, double h, const char* from = nullptr, bool bold = false, const char* align = "left") {
  return "{\"text\":\"" + t + "\",\"at\":[" + num(x) + "," + num(y) + "],\"h\":" + num(h) + ",\"align\":\"" + align + "\"" +
         (bold ? ",\"bold\":true" : "") + (from ? std::string(",\"from\":\"") + from + "\"" : "") + "}";
}
std::string field(const std::string& name, double x, double y, double h, const char* from = nullptr, bool bold = false, const std::string& value = "") {
  return "{\"field\":\"" + name + "\",\"at\":[" + num(x) + "," + num(y) + "],\"h\":" + num(h) + (bold ? ",\"bold\":true" : "") +
         (value.empty() ? "" : ",\"value\":\"" + value + "\"") + (from ? std::string(",\"from\":\"") + from + "\"" : "") + "}";
}

// 180 x 46 in the corner, the fields of ISO 7200.
std::string engineering() {
  std::vector<std::string> e;
  e.push_back("{\"rect\":[0,0,180,46],\"w\":0.5}");
  for (double y : {8.0, 16.0, 28.0, 37.0}) e.push_back(line(0, y, 180, y));
  auto cell = [&](double x, double y, double h, const std::string& label, const std::string& key, double size, const std::string& value = "") {
    if (x > 0) e.push_back(line(x, y, x, y + h));
    e.push_back(words(label, x + 1.2, y + h - 2.4, 1.6));
    e.push_back(field(key, x + 2, y + 1.6, size, nullptr, false, value));
  };
  cell(0, 0, 8, "DRAWN BY", "DrawnBy", 2.5), cell(45, 0, 8, "CHECKED BY", "CheckedBy", 2.5), cell(90, 0, 8, "APPROVED BY", "ApprovedBy", 2.5),
      cell(135, 0, 8, "DATE", "Date", 2.5);
  cell(0, 8, 8, "DRAWING NO.", "DrawingNo", 2.5), cell(90, 8, 8, "SCALE", "Scale", 2.5), cell(135, 8, 8, "REVISION", "Revision", 2.5, "R0");
  e.push_back(words("SHEET", 61.2, 13.6, 1.6)), e.push_back(line(60, 8, 60, 16));
  e.push_back(field("PageNumber", 64, 9.6, 2.5)), e.push_back(words("OF", 72, 9.6, 2.5)), e.push_back(field("NumPages", 79, 9.6, 2.5));
  cell(0, 16, 12, "DRAWING TITLE", "Title", 4.5);
  cell(0, 28, 9, "PROJECT", "Project", 3), cell(120, 28, 9, "CLIENT", "Client", 3);
  e.push_back(field("Company", 3, 39.5, 4, nullptr, true));
  return "{\"name\":\"Engineering\",\"about\":\"Border and title block in the lower right corner\",\"width\":180,\"height\":46,\"margin\":10,\"frame\":\"around\",\"elements\":[" +
         cells(e) + "]}";
}

// A 60 mm strip down the right side, as wide-format sheets often have.
std::string strip() {
  std::vector<std::string> e;
  e.push_back("{\"rect\":[0,0,60,0],\"w\":0.5,\"from\":\"strip\"}");
  auto top = [&](double down, const std::string& label, const std::string& key, double size) {
    e.push_back(line(0, down, 60, down, 0.18, "top"));
    e.push_back(words(label, 2, down + 3.4, 1.6, "top"));
    e.push_back(field(key, 2, down + 9.5, size, "top"));
  };
  e.push_back(field("Company", 2, 9, 4, "top", true));
  top(14, "PROJECT", "Project", 3), top(30, "CLIENT", "Client", 3), top(46, "LOCATION", "Location", 3);
  e.push_back(line(0, 62, 60, 62, 0.18, "top")), e.push_back(words("NOTES", 2, 65.4, 1.6, "top"));
  auto up = [&](double y, double h, const std::string& label, const std::string& key, double size, const std::string& value = "") {
    e.push_back(line(0, y + h, 60, y + h));
    e.push_back(words(label, 2, y + h - 3, 1.6));
    e.push_back(field(key, 2, y + 2, size, nullptr, false, value));
  };
  up(0, 10, "DRAWING NO.", "DrawingNo", 3), up(10, 10, "REVISION", "Revision", 3, "R0"), up(20, 10, "DATE", "Date", 3), up(30, 10, "SCALE", "Scale", 3),
      up(40, 10, "CHECKED BY", "CheckedBy", 2.5), up(50, 10, "DRAWN BY", "DrawnBy", 2.5), up(60, 16, "DRAWING TITLE", "Title", 4);
  e.push_back(words("SHEET", 36, 17, 1.6)), e.push_back(field("PageNumber", 38, 12, 2.5)), e.push_back(words("OF", 46, 12, 2.5)), e.push_back(field("NumPages", 52, 12, 2.5));
  return "{\"name\":\"Engineering strip\",\"about\":\"Border with a title strip down the right side\",\"width\":60,\"height\":150,\"margin\":10,\"frame\":\"around\",\"strip\":true,\"elements\":[" +
         cells(e) + "]}";
}

const std::vector<std::string>& builtIn() {
  static const std::vector<std::string> v = {
      engineering(), strip(),
      "{\"name\":\"Plain border\",\"about\":\"A border and nothing else\",\"width\":0,\"height\":0,\"margin\":10,\"frame\":\"around\",\"elements\":[]}"};
  return v;
}

std::vector<std::string>& folders() {
  static std::vector<std::string> f;
  return f;
}

}  // namespace

Template parse(const std::string& text) {
  Template t;
  try {
    const json j = json::parse(text);
    t.name = j.at("name").get<std::string>(), t.about = j.value("about", "");
    t.width = j.at("width").get<double>(), t.height = j.at("height").get<double>();
    t.margin = j.value("margin", 10.0), t.strip = j.value("strip", false);
    t.font = j.value("font", "Arial");
    const std::string frame = j.value("frame", "around");
    t.frame = frame == "none" ? Template::Frame::None : frame == "above" ? Template::Frame::Above : Template::Frame::Around;
    for (const json& q : j.at("elements")) {
      Element e;
      const std::string from = q.value("from", "block");
      e.from = from == "left" ? Element::From::Left : from == "top" ? Element::From::Top : Element::From::Block;
      e.width = q.value("w", 0.18), e.height = q.value("h", 2.5), e.bold = q.value("bold", false), e.color = colorOf(q);
      const std::string align = q.value("align", "left");
      e.align = align == "center" ? 0 : align == "right" ? 1 : -1;
      if (q.contains("line") || q.contains("rect")) {
        const bool r = q.contains("rect");
        const json& v = q.at(r ? "rect" : "line");
        e.kind = r ? Element::Kind::Rect : Element::Kind::Line;
        e.x0 = v.at(0), e.y0 = v.at(1), e.x1 = v.at(2), e.y1 = v.at(3);
        // "strip": as high as the sheet leaves.
        if (from == "strip") e.text = "strip";
      } else if (q.contains("fill")) {
        e.kind = Element::Kind::Fill;
        for (const json& loop : q.at("fill")) {
          std::vector<Point> p;
          for (std::size_t i = 0; i + 1 < loop.size(); i += 2) p.push_back({loop.at(i).get<double>(), loop.at(i + 1).get<double>()});
          if (p.size() > 2) e.loops.push_back(std::move(p));
        }
      } else {
        e.kind = q.contains("field") ? Element::Kind::Field : Element::Kind::Text;
        e.text = q.at(q.contains("field") ? "field" : "text").get<std::string>();
        e.value = q.value("value", "");
        e.x0 = q.at("at").at(0), e.y0 = q.at("at").at(1);
      }
      t.elements.push_back(std::move(e));
    }
  } catch (const std::exception& x) {
    throw std::runtime_error(std::string("not a sheet template: ") + x.what());
  }
  if (t.name.empty() || !(t.width >= 0) || !(t.height >= 0) || !(t.margin >= 0)) throw std::runtime_error("not a sheet template: a name and sizes are needed");
  return t;
}

void addFolder(const std::string& folder) {
  if (!folder.empty() && std::find(folders().begin(), folders().end(), folder) == folders().end()) folders().push_back(folder);
}

namespace {
// share/<program>/templates beside the program, and the templates folder among the user's settings, so
// the app, the command line and the AI tools all find the same ones.
std::vector<std::string> standardFolders() {
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::path exe, home;
#if defined(_WIN32)
  wchar_t b[4096];
  const DWORD n = GetModuleFileNameW(nullptr, b, 4096);
  exe = fs::path(std::wstring(b, n));
  if (const wchar_t* e = _wgetenv(L"AKRITI_HOME")) home = e;
  else if (const wchar_t* a = _wgetenv(L"LOCALAPPDATA")) home = fs::path(a) / "Akriti";
#else
#if defined(__APPLE__)
  char b[4096];
  uint32_t n = sizeof b;
  if (_NSGetExecutablePath(b, &n) == 0) exe = fs::weakly_canonical(b, ec);
#else
  exe = fs::read_symlink("/proc/self/exe", ec);
#endif
  if (const char* e = std::getenv("AKRITI_HOME")) home = e;
  else if (const char* h = std::getenv("HOME")) home = fs::path(h) / ".local" / "share" / "akriti";
#endif
  std::vector<std::string> out;
  auto put = [&](const fs::path& p) {
    const std::u8string s = p.lexically_normal().u8string();
    out.emplace_back(s.begin(), s.end());
  };
  if (!exe.empty()) put(exe.parent_path() / ".." / "share" / AK_APP_SLUG / "templates");
  if (!home.empty()) put(home / "templates");
  return out;
}
}  // namespace

std::vector<Template> all() {
  std::vector<Template> out;
  auto put = [&](Template t) {
    for (auto& o : out)
      if (draft::sameName(o.name, t.name)) return (void)(o = std::move(t));
    out.push_back(std::move(t));
  };
  for (auto& s : builtIn()) put(parse(s));
  std::vector<std::string> where = standardFolders();
  where.insert(where.end(), folders().begin(), folders().end());
  for (auto& dir : where) {
    std::error_code ec;
    std::vector<std::filesystem::path> files;
    for (auto& f : std::filesystem::directory_iterator(std::filesystem::path(std::u8string(dir.begin(), dir.end())), ec))
      if (f.path().extension() == ".shtemplate") files.push_back(f.path());
    std::sort(files.begin(), files.end());
    for (auto& p : files) {
      std::ifstream f(p, std::ios::binary);
      std::stringstream s;
      s << f.rdbuf();
      try {
        put(parse(s.str()));
      } catch (const std::exception&) {
        // A broken file is left out; the others still work.
      }
    }
  }
  return out;
}

Template find(const std::string& name) {
  for (auto& t : all())
    if (draft::sameName(t.name, name)) return t;
  std::string known;
  for (auto& t : all()) known += (known.empty() ? "" : ", ") + t.name;
  throw std::runtime_error("there is no sheet template called " + name + " (there are: " + known + ")");
}

std::vector<std::string> fields(const Template& t) {
  std::vector<std::string> out;
  for (auto& e : t.elements)
    if (e.kind == Element::Kind::Field && e.text != "PageNumber" && e.text != "NumPages" && std::find(out.begin(), out.end(), e.text) == out.end())
      out.push_back(e.text);
  return out;
}

Placed place(const Template& t, double width, double height, double margin) {
  if (margin < 0) margin = t.margin;
  if (!(width > 20) || !(height > 20) || margin * 2 >= std::min(width, height) - 10) throw std::runtime_error("the paper is too small for this template");
  Placed p;
  p.width = width, p.height = height;
  const double roomW = width - 2 * margin, roomH = height - 2 * margin;
  // The block keeps its size on large sheets (as title blocks do) and shrinks to fit small ones.
  double k = 1;
  if (t.width > 0) k = std::min(1.0, t.strip ? std::min(roomW / (t.width * 3), roomH / t.height) : roomW / t.width);
  const double bw = t.width * k, bh = t.strip ? roomH : t.height * k;
  const double bx = width - margin - bw, by = margin;
  p.left = margin, p.bottom = margin, p.right = width - margin, p.top = height - margin;
  if (t.strip) p.right = bx;
  else if (t.height > 0) p.bottom = margin + bh;
  if (t.frame != Template::Frame::None) {
    const double fy = t.frame == Template::Frame::Above ? p.bottom : margin;
    Element e;
    e.kind = Element::Kind::Rect, e.x0 = margin, e.y0 = fy, e.x1 = width - margin, e.y1 = height - margin, e.width = 0.35;
    p.elements.push_back(e);
  }
  // Words beside the block go above it when there is no room left of it.
  const bool beside = bx - margin >= 40 * k;
  for (const Element& q : t.elements) {
    Element e = q;
    auto to = [&](double& x, double& y) {
      if (q.from == Element::From::Left) x = margin + x * k, y = margin + y * k + (beside ? 0 : bh + 3);
      else if (q.from == Element::From::Top) x = bx + x * k, y = by + bh - y * k;
      else x = bx + x * k, y = by + y * k;
    };
    if (e.kind == Element::Kind::Rect && e.text == "strip") {
      e.x0 = bx, e.y0 = by, e.x1 = bx + bw, e.y1 = by + bh, e.text.clear();
    } else {
      to(e.x0, e.y0);
      if (e.kind == Element::Kind::Line || e.kind == Element::Kind::Rect) to(e.x1, e.y1);
      for (auto& loop : e.loops)
        for (auto& pt : loop) to(pt[0], pt[1]);
    }
    e.height *= k, e.width *= std::max(k, 0.7);
    e.from = Element::From::Block;
    p.elements.push_back(std::move(e));
  }
  return p;
}

namespace {

// Loops as faces with their holes: a loop inside an odd number of others is a hole.
struct Nested {
  std::vector<std::pair<std::size_t, std::vector<std::size_t>>> faces;   // outline, holes
};
bool inside(const std::vector<Point>& poly, const Point& q) {
  bool in = false;
  for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
    if ((poly[i][1] > q[1]) != (poly[j][1] > q[1]) && q[0] < (poly[j][0] - poly[i][0]) * (q[1] - poly[i][1]) / (poly[j][1] - poly[i][1]) + poly[i][0]) in = !in;
  return in;
}
Nested nest(const std::vector<std::vector<Point>>& loops) {
  std::vector<int> depth(loops.size(), 0);
  std::vector<std::vector<std::size_t>> around(loops.size());
  for (std::size_t i = 0; i < loops.size(); ++i)
    for (std::size_t j = 0; j < loops.size(); ++j)
      if (i != j && inside(loops[j], loops[i][0])) ++depth[i], around[i].push_back(j);
  Nested n;
  for (std::size_t i = 0; i < loops.size(); ++i) {
    if (depth[i] % 2) continue;
    n.faces.push_back({i, {}});
    for (std::size_t h = 0; h < loops.size(); ++h)
      if (depth[h] == depth[i] + 1 && std::find(around[h].begin(), around[h].end(), i) != around[h].end()) n.faces.back().second.push_back(h);
  }
  return n;
}

}  // namespace

std::vector<ObjectId> apply(Document& doc, LayoutId id, const Template& t, double margin) {
  const Layout* l = doc.layout(id);
  if (!l) throw GeometryError("open a layout first");
  Placed p;
  try {
    p = place(t, l->width, l->height, margin);
  } catch (const std::runtime_error& x) {
    throw GeometryError(x.what());
  }
  Transaction tx(doc, "Sheet template");
  std::vector<ObjectId> made;
  std::set<std::string> taken;
  for (auto& [oid, o] : doc.state().objects) taken.insert(o->groups.begin(), o->groups.end());
  std::string group = "Title block " + l->name;
  for (int i = 2; taken.count(group); ++i) group = "Title block " + l->name + " " + std::to_string(i);
  auto put = [&](Object o, std::uint32_t c) {
    o.space = id, o.layer = doc.state().currentLayer, o.groups = {group};
    const Color col{std::uint8_t(c >> 16), std::uint8_t(c >> 8), std::uint8_t(c)};
    if (c) o.color = col;
    o.plot.printColor = col;
    made.push_back(doc.add(std::move(o)));
  };
  auto edge = [&](double x0, double y0, double x1, double y1, double w) {
    if (std::hypot(x1 - x0, y1 - y0) < 1e-6) return;
    Object o;
    o.shape = BRepBuilderAPI_MakeEdge(gp_Pnt(x0, y0, 0), gp_Pnt(x1, y1, 0)).Edge();
    o.plot.printWidth = w;
    put(std::move(o), 0);
  };
  std::map<std::string, std::string> start;
  for (const Element& e : p.elements) {
    if (e.kind == Element::Kind::Line) {
      edge(e.x0, e.y0, e.x1, e.y1, e.width);
    } else if (e.kind == Element::Kind::Rect) {
      Object o;
      o.shape = layouts::frameShape({e.x0, e.y0, e.x1, e.y1});
      o.plot.printWidth = e.width;
      put(std::move(o), e.color);
    } else if (e.kind == Element::Kind::Fill) {
      BRep_Builder b;
      TopoDS_Compound all;
      b.MakeCompound(all);
      auto wire = [](const std::vector<Point>& loop) {
        BRepBuilderAPI_MakePolygon poly;
        for (auto& q : loop) poly.Add(gp_Pnt(q[0], q[1], 0));
        poly.Close();
        return poly.IsDone() ? poly.Wire() : TopoDS_Wire();
      };
      bool any = false;
      for (auto& [out, holes] : nest(e.loops).faces) {
        const TopoDS_Wire w = wire(e.loops[out]);
        if (w.IsNull()) continue;
        BRepBuilderAPI_MakeFace f(gp_Pln(), w);
        for (auto h : holes) {
          TopoDS_Wire hw = wire(e.loops[h]);
          if (!hw.IsNull()) f.Add(TopoDS::Wire(hw.Reversed()));
        }
        if (f.IsDone()) b.Add(all, f.Face()), any = true;
      }
      if (!any) continue;
      Object o;
      o.shape = all;
      DraftingComponent d;
      d.hatch = "Solid";
      o.drafting = d;
      o.color = Color{std::uint8_t(e.color >> 16), std::uint8_t(e.color >> 8), std::uint8_t(e.color)};
      put(std::move(o), e.color);
    } else {
      const bool isField = e.kind == Element::Kind::Field;
      std::string words = e.text;
      if (isField) {
        if (e.text == "PageNumber") words = "%<PageNumber()>%";
        else if (e.text == "NumPages") words = "%<NumPages()>%";
        else {
          words = "%<LayoutUserText(\"" + e.text + "\")>%";
          if (!e.value.empty() && !l->userText.count(e.text)) start[e.text] = e.value;
        }
      }
      Annotation a;
      a.kind = "Text", a.text = words, a.points = {{e.x0, e.y0, 0}};
      annotation::override_(a, "TextHeight", num(e.height)), annotation::override_(a, "ModelScale", "1");
      annotation::override_(a, "Font", t.font);
      annotation::override_(a, "HorizontalAlign", e.align < 0 ? "Left" : e.align > 0 ? "Right" : "Center"), annotation::override_(a, "VerticalAlign", "Bottom");
      if (e.bold) annotation::override_(a, "Bold", "Yes");
      a.styled["OnPage"] = std::to_string(id);
      annotation::resolve(doc, a);
      Object o;
      o.shape = drafting::build(a), o.annotation = a;
      put(std::move(o), e.color);
    }
  }
  const auto f = fields(t);
  if (std::find(f.begin(), f.end(), "Date") != f.end() && !l->userText.count("Date") && sheets::titleValue(doc, "Date").empty()) start["Date"] = sheets::dateToday();
  layouts::setUserText(doc, {id}, start);
  return made;
}

LayoutId newPage(Document& doc, const Template& t, double width, double height, const std::string& name, const std::string& view, double margin) {
  Transaction tx(doc, "New sheet");
  layouts::NewLayout what;
  what.name = layouts::freeName(doc, name.empty() ? "Sheet" : name);
  what.width = width, what.height = height, what.details = 0;
  const LayoutId id = layouts::create(doc, what);
  apply(doc, id, t, margin);
  if (!view.empty()) {
    const Placed p = place(t, width, height, margin);
    const layouts::Rect r{p.left + 2, p.bottom + 2, p.right - 2, p.top - 2};
    if (r.width() > 10 && r.height() > 10) {
      // The detail's own outline is there to pick it by; the sheet has its border already.
      const ObjectId detail = layouts::addDetail(doc, id, r, view);
      Object o = *doc.get(detail);
      o.plot.printWidth = kNoPrint;
      doc.replace(detail, std::move(o));
    }
  }
  return id;
}

std::string newSheet(draft::MemDb& db, const Template& t, double width, double height, const std::string& name, double margin, bool viewport,
                     const std::map<std::string, std::string>& filled) {
  using namespace draft;
  const Placed p = place(t, width, height, margin);
  Tables tables = db.tables();
  auto taken = [&](const std::string& n) {
    if (sameName(n, "Model")) return true;
    for (auto& l : tables.layouts)
      if (sameName(l.name, n)) return true;
    return false;
  };
  const std::string base = name.empty() ? "Sheet" : name;
  std::string sheet = base;
  for (int i = 2; taken(sheet) || (name.empty() && sheet == base); ++i) sheet = base + " " + std::to_string(i);
  LayoutDef l;
  l.name = sheet, l.width = width, l.height = height, l.margin = margin < 0 ? t.margin : margin;
  const std::string paper = layouts::pageSizeName(width, height);
  l.paper = paper.empty() ? "Custom" : paper;
  tables.layouts.push_back(l);
  const std::string layer = "Title block";
  if (!tables.layer(layer)) {
    LayerDef d;
    d.name = layer, d.color = 7;
    tables.layers.push_back(d);
  }
  // Arial words use the drawing's own Standard style; another face gets a style of its own.
  const std::string plainStyle = t.font == "Arial" ? std::string("Standard") : "Title " + t.font;
  const std::string boldStyle = "Title " + (t.font == "Arial" ? std::string() : t.font + " ") + "bold";
  if (!tables.textStyleDef(plainStyle)) tables.textStyles.push_back({plainStyle, t.font, 0, 1, 0});
  if (!tables.textStyleDef(boldStyle)) tables.textStyles.push_back({boldStyle, t.font + " Bold", 0, 1, 0});

  auto block = std::make_shared<draft::BlockDef>();
  std::string bname = "TB " + t.name + " " + num(width) + "x" + num(height);
  for (int i = 2; tables.blocks.count(bname); ++i) bname = "TB " + t.name + " " + num(width) + "x" + num(height) + " " + std::to_string(i);
  block->name = bname;
  auto plain = [&](EType type, std::uint32_t c) {
    Entity e;
    e.type = type;
    e.props.layer = "0", e.props.color = kByBlock, e.props.lineweight = kLwByBlock, e.props.linetype = "Continuous";
    if (c) e.props.trueColor = c;
    return e;
  };
  auto line = [&](double x0, double y0, double x1, double y1, double w) {
    Entity e = plain(EType::Line, 0);
    e.props.lineweight = int(std::lround(w * 100));
    e.v = {{{x0, y0}}, {{x1, y1}}};
    block->entities.push_back(e);
  };
  std::vector<Entity> own;
  for (const Element& q : p.elements) {
    if (q.kind == Element::Kind::Line) {
      line(q.x0, q.y0, q.x1, q.y1, q.width);
    } else if (q.kind == Element::Kind::Rect) {
      line(q.x0, q.y0, q.x1, q.y0, q.width), line(q.x1, q.y0, q.x1, q.y1, q.width);
      line(q.x1, q.y1, q.x0, q.y1, q.width), line(q.x0, q.y1, q.x0, q.y0, q.width);
    } else if (q.kind == Element::Kind::Fill) {
      Entity h = plain(EType::Hatch, q.color);
      h.pattern = "SOLID";
      for (auto& loop : q.loops) {
        std::vector<Vertex> v;
        for (auto& pt : loop) v.push_back({{pt[0], pt[1]}});
        h.loops.push_back(std::move(v));
      }
      block->entities.push_back(h);
    } else {
      const bool isField = q.kind == Element::Kind::Field;
      std::string words = q.text, field;
      if (isField) {
        if (q.text == "PageNumber") field = "%<SheetNumber>%", words = "1";
        else if (q.text == "NumPages") field = "%<Sheets>%", words = "1";
        else if (auto it = filled.find(q.text); it != filled.end() && !it->second.empty()) words = it->second;
        else words = q.text == "Date" ? sheets::dateToday() : !q.value.empty() ? q.value : std::string("-");
      }
      Entity e = plain(EType::Text, q.color);
      e.text = words, e.height = q.height, e.style = q.bold ? boldStyle : plainStyle;
      e.attach = 0;                                  // x, y is where the letters stand
      double x = q.x0;
      if (q.align >= 0) {
        const TextStyleDef* s = tables.textStyleDef(e.style);
        x -= textWidth(words, s ? *s : TextStyleDef{}, q.height) * (q.align > 0 ? 1.0 : 0.5);
      }
      e.v = {{{x, q.y0}}};
      if (isField) {               // words that are filled in stay texts of the sheet, edited by double-click
        e.props.layer = layer, e.props.color = kByLayer, e.props.lineweight = kLwByLayer, e.props.linetype = "ByLayer";
        e.field = field;
        e.group = "Title " + sheet + " " + q.text;
        own.push_back(e);
      } else {
        block->entities.push_back(e);
      }
    }
  }
  tables.blocks[bname] = block;
  db.begin("Sheet template");
  db.setTables(tables);
  Entity ins;
  ins.type = EType::Insert, ins.block = bname, ins.space = sheet;
  ins.props.layer = layer, ins.props.color = kByLayer;
  ins.v = {{{0, 0}}};
  db.add(ins);
  for (auto& e : own) {
    e.space = sheet;
    db.add(e);
  }
  if (viewport && p.top - p.bottom > 10 && p.right - p.left > 10) {
    Box2 all;
    for (Id i : db.orderOf("")) {
      const auto ty = db.get(i)->type;
      if (ty != EType::XLine && ty != EType::Ray && db.visible(i)) all.add(db.box(i));
    }
    Entity v;
    v.type = EType::Viewport, v.space = sheet;
    v.props.layer = "Defpoints";
    if (!db.tables().layer("Defpoints")) {
      Tables t2 = db.tables();
      LayerDef d;
      d.name = "Defpoints", d.plot = false;
      t2.layers.push_back(d);
      db.setTables(t2);
    }
    const double w = p.right - p.left - 4, h = p.top - p.bottom - 4;
    v.sx = w, v.sy = h;
    double scale = 1;
    P2 mid{w / 2, h / 2};
    if (all.valid()) {
      scale = std::min(w / std::max(all.hi.x - all.lo.x, 1e-9), h / std::max(all.hi.y - all.lo.y, 1e-9)) * 0.95;
      mid = all.center();
    }
    v.v = {{{(p.left + p.right) / 2, (p.bottom + p.top) / 2}}, {mid}};
    v.patternScale = scale;
    db.add(v);
  }
  db.commit();
  return sheet;
}

}  // namespace ak::sheets::templates
