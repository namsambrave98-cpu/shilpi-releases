// Pages and details: making, copying and changing them. What they print is in layout_print.cpp.
#include <akriti/annotation.hpp>
#include <akriti/blocks.hpp>
#include <akriti/clipping.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layers.hpp>
#include <akriti/layouts.hpp>
#include <akriti/materials.hpp>
#include <akriti/sheets.hpp>
#include <akriti/units.hpp>

#include <BRep_Tool.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace ak::layouts {

namespace {
constexpr double kPi = 3.14159265358979323846;
double rad(double d) { return d * kPi / 180; }

Vec3 plainDir(const DetailView& d) {
  if (d.kind == "Top") return {0, 0, -1};
  if (d.kind == "Bottom") return {0, 0, 1};
  if (d.kind == "Front") return {0, 1, 0};
  if (d.kind == "Back") return {0, -1, 0};
  if (d.kind == "Right") return {-1, 0, 0};
  if (d.kind == "Left") return {1, 0, 0};
  double cp = std::cos(rad(d.pitch)), sp = std::sin(rad(d.pitch));
  return Vec3{-cp * std::cos(rad(d.yaw)), -cp * std::sin(rad(d.yaw)), -sp}.normalized();
}
Vec3 plainUp(const std::string& kind, const Vec3& f) {
  if (kind == "Top") return {0, 1, 0};
  if (kind == "Bottom") return {0, -1, 0};
  if (kind != "Perspective") return {0, 0, 1};
  Vec3 r = f.cross({0, 0, 1});
  if (r.length() < 1e-9) r = {1, 0, 0};
  return r.normalized().cross(f).normalized();
}
}  // namespace

void refreshTexts(Document& doc) {
  const ViewContext before = doc.view();
  std::vector<ObjectPtr> texts;
  for (auto& o : *doc.special())
    if (o->space && o->annotation && annotation::hasFields(o->annotation->text)) texts.push_back(o);
  for (auto& o : texts) {
    Object c = *o;
    Annotation& a = *c.annotation;
    a.styled["OnPage"] = std::to_string(o->space);
    doc.peekView({o->space, 0});
    annotation::resolve(doc, a);
    doc.peekView(before);
    if (a.fields == o->annotation->fields) continue;
    c.shape = drafting::build(a);
    doc.replace(o->id, c);
  }
}

// ---- pages ----------------------------------------------------------------------------------------

const std::vector<PageSize>& pageSizes() {
  static const std::vector<PageSize> v = {
      {"A4", 210, 297},     {"A3", 297, 420},     {"A2", 420, 594},      {"A1", 594, 841},      {"A0", 841, 1189},
      {"A5", 148, 210},     {"B3", 353, 500},     {"B2", 500, 707},      {"B1", 707, 1000},     {"Letter", 215.9, 279.4},
      {"Legal", 215.9, 355.6}, {"Tabloid", 279.4, 431.8}, {"ANSI C", 431.8, 558.8}, {"ANSI D", 558.8, 863.6}, {"ANSI E", 863.6, 1117.6},
      {"Arch A", 228.6, 304.8}, {"Arch B", 304.8, 457.2}, {"Arch C", 457.2, 609.6}, {"Arch D", 609.6, 914.4}, {"Arch E", 914.4, 1219.2}};
  return v;
}

std::string pageSizeName(double w, double h) {
  double a = std::min(w, h), b = std::max(w, h);
  for (auto& s : pageSizes())
    if (std::abs(s.width - a) < 0.3 && std::abs(s.height - b) < 0.3) return s.name;
  return "";
}

std::string freeName(const Document& doc, const std::string& base) {
  auto used = [&](const std::string& n) {
    for (auto& l : doc.state().layouts)
      if (l.name == n) return true;
    return false;
  };
  if (!base.empty() && !used(base)) return base;
  std::string stem = base.empty() ? "Page" : base;
  for (int i = base.empty() ? int(doc.state().layouts.size()) + 1 : 2;; ++i)
    if (std::string n = stem + " " + std::to_string(i); !used(n)) return n;
}

const Layout* byName(const Document& doc, const std::string& name) {
  for (auto& l : doc.state().layouts)
    if (l.name == name) return &l;
  char* end = nullptr;
  long n = std::strtol(name.c_str(), &end, 10);
  if (!name.empty() && !*end && n >= 1 && n <= long(doc.state().layouts.size())) return &doc.state().layouts[std::size_t(n - 1)];
  return nullptr;
}

void checkSize(double w, double h) {
  if (!(w >= 10 && h >= 10 && w <= 20000 && h <= 20000)) throw GeometryError("a page must be between 10 mm and 20 m on each side");
}

LayoutId create(Document& doc, const NewLayout& w) {
  checkSize(w.width, w.height);
  if (!w.name.empty() && freeName(doc, w.name) != w.name) throw GeometryError("there is already a layout called " + w.name);
  LayoutId id = 1;
  Transaction tx(doc, "New layout");
  doc.editState("New layout", [&](Document::State& s) {
    for (auto& l : s.layouts) id = std::max(id, l.id + 1);
    // Undo can leave objects of a deleted page only in older states, never in this one.
    Layout l;
    l.id = id;
    l.name = w.name.empty() ? freeName(doc) : w.name;
    l.width = w.width, l.height = w.height;
    s.layouts.push_back(l);
  });
  const double m = std::clamp(std::min(w.width, w.height) * 0.035, 5.0, 20.0), g = m / 2;
  const double x0 = m, x1 = w.width - m, y0 = m, y1 = w.height - m, xm = w.width / 2, ym = w.height / 2;
  auto put = [&](double ax, double ay, double bx, double by, const char* kind) { return addDetail(doc, id, {ax, ay, bx, by}, kind); };
  std::vector<ObjectId> made;
  switch (std::clamp(w.details, 0, 4)) {
    case 1: put(x0, y0, x1, y1, "Top"); break;
    case 2:
      made.push_back(put(x0, y0, xm - g / 2, y1, "Top"));
      put(xm + g / 2, y0, x1, y1, "Perspective");
      break;
    case 3:
      made.push_back(put(x0, ym + g / 2, xm - g / 2, y1, w.thirdAngle ? "Top" : "Front"));
      made.push_back(put(x0, y0, xm - g / 2, ym - g / 2, w.thirdAngle ? "Front" : "Top"));
      put(xm + g / 2, y0, x1, y1, "Perspective");
      break;
    case 4: {
      // Third angle: the top view above the front view, the right view beside it. First angle: below and
      // the left view beside it.
      const char* over = w.thirdAngle ? "Top" : "Front";
      const char* under = w.thirdAngle ? "Front" : "Top";
      made.push_back(put(x0, ym + g / 2, xm - g / 2, y1, over));
      made.push_back(put(x0, y0, xm - g / 2, ym - g / 2, under));
      if (w.thirdAngle) {
        made.push_back(put(xm + g / 2, y0, x1, ym - g / 2, "Right"));
        put(xm + g / 2, ym + g / 2, x1, y1, "Perspective");
      } else {
        made.push_back(put(xm + g / 2, ym + g / 2, x1, y1, "Left"));
        put(xm + g / 2, y0, x1, ym - g / 2, "Perspective");
      }
      break;
    }
    default: break;
  }
  // Views of one drawing share a scale, the smallest that all of them need.
  double scale = 0;
  for (auto d : made) scale = std::max(scale, doc.get(d)->detail->scale);
  for (auto d : made) editDetail(doc, d, "New layout", [&](DetailView& v) { v.scale = scale; });
  refreshTexts(doc);            // texts that say how many pages there are
  return id;
}

LayoutId copy(Document& doc, LayoutId id, const std::string& name) {
  const Layout* src = doc.layout(id);
  if (!src) throw GeometryError("there is no such layout");
  Transaction tx(doc, "Copy layout");
  Layout l = *src;
  LayoutId nid = 1;
  l.name = freeName(doc, name.empty() ? src->name + " - Copy" : name);
  doc.editState("Copy layout", [&](Document::State& s) {
    for (auto& x : s.layouts) nid = std::max(nid, x.id + 1);
    l.id = nid;
    auto at = std::find_if(s.layouts.begin(), s.layouts.end(), [&](const Layout& x) { return x.id == id; });
    s.layouts.insert(at == s.layouts.end() ? at : at + 1, l);
  });
  // Groups of the copy are groups of its own, so that picking on one page leaves the other alone.
  std::map<std::string, std::string> groups;
  std::set<std::string> taken;
  for (auto& [oid, o] : doc.state().objects) taken.insert(o->groups.begin(), o->groups.end());
  std::map<ObjectId, ObjectId> ids;   // on the old page, and on the copy
  for (auto& o : objectsOn(doc, id)) {
    Object n = *o;
    n.id = kNoObject;
    n.space = nid;
    for (auto& g : n.groups) {
      auto& to = groups[g];
      for (int i = 2; to.empty(); ++i)
        if (std::string t = g + " " + std::to_string(i); taken.insert(t).second) to = t;
      g = to;
    }
    ids[o->id] = doc.add(n);
  }
  // Notes on the copy are tied to, and read through, what is on the copy.
  for (auto& [was, now] : ids) {
    auto o = doc.get(now);
    if (!o->annotation) continue;
    Object c = *o;
    annotation::renumber(*c.annotation, [&](ObjectId x) {
      auto it = ids.find(x);
      return it == ids.end() ? x : it->second;
    });
    if (!(*c.annotation == *o->annotation)) doc.replace(now, c);
  }
  refreshTexts(doc);
  return nid;
}

void remove(Document& doc, LayoutId id) {
  Transaction tx(doc, "Delete layout");
  for (auto& o : objectsOn(doc, id)) doc.remove(o->id);
  doc.editState("Delete layout", [&](Document::State& s) {
    std::erase_if(s.layouts, [&](const Layout& l) { return l.id == id; });
  });
  refreshTexts(doc);
}

void rename(Document& doc, LayoutId id, const std::string& name) {
  auto* l = doc.layout(id);
  if (!l || l->name == name) return;
  if (name.empty()) throw GeometryError("a layout needs a name");
  if (freeName(doc, name) != name) throw GeometryError("there is already a layout called " + name);
  Transaction tx(doc, "Rename layout");
  doc.editState("Rename layout", [&](Document::State& s) {
    for (auto& x : s.layouts)
      if (x.id == id) x.name = name;
  });
  refreshTexts(doc);            // texts that say the page's name or number
}

void move(Document& doc, LayoutId id, int places) {
  Transaction tx(doc, "Move layout");
  doc.editState("Move layout", [&](Document::State& s) {
    auto it = std::find_if(s.layouts.begin(), s.layouts.end(), [&](const Layout& l) { return l.id == id; });
    if (it == s.layouts.end()) return;
    long at = it - s.layouts.begin(), to = std::clamp<long>(at + places, 0, long(s.layouts.size()) - 1);
    Layout l = *it;
    s.layouts.erase(it);
    s.layouts.insert(s.layouts.begin() + to, l);
  });
  refreshTexts(doc);
}

void move(Document& doc, const std::set<LayoutId>& ids, int places) {
  if (!places || ids.empty()) return;
  Transaction tx(doc, "Move layout");
  doc.editState("Move layout", [&](Document::State& s) {
    auto& v = s.layouts;
    for (int k = 0; k < std::abs(places); ++k) {
      // One step at a time, from the side they move to; one that cannot move holds those behind it.
      const int n = int(v.size()), way = places < 0 ? -1 : 1;
      for (int i = places < 0 ? 0 : n - 1; i >= 0 && i < n; i -= way) {
        const int to = i + way;
        if (!ids.count(v[std::size_t(i)].id) || to < 0 || to >= n || ids.count(v[std::size_t(to)].id)) continue;
        std::swap(v[std::size_t(i)], v[std::size_t(to)]);
      }
    }
  });
  refreshTexts(doc);
}

void resize(Document& doc, LayoutId id, double width, double height) {
  checkSize(width, height);
  if (!doc.layout(id)) throw GeometryError("there is no such layout");
  doc.editState("Layout size", [&](Document::State& s) {
    for (auto& l : s.layouts)
      if (l.id == id) l.width = width, l.height = height;
  });
  refreshTexts(doc);
}

// ---- the page's own words

void setUserText(Document& doc, const std::vector<LayoutId>& ids, const std::map<std::string, std::string>& words) {
  Transaction tx(doc, "Layout text");
  doc.editState("Layout text", [&](Document::State& s) {
    for (auto& l : s.layouts) {
      if (std::find(ids.begin(), ids.end(), l.id) == ids.end()) continue;
      for (auto& [k, v] : words) {
        if (k.empty()) continue;
        if (v.empty()) l.userText.erase(k);
        else l.userText[k] = v;
      }
    }
  });
  refreshTexts(doc);
}

std::string userWord(const Document& doc, LayoutId id, const std::string& key) {
  const Layout* l = doc.layout(id);
  if (!l) return "-";
  if (auto it = l->userText.find(key); it != l->userText.end()) return it->second;
  const auto& notes = doc.state().notes;
  if (auto it = notes.find(key); it != notes.end() && !it->second.empty()) return it->second;
  if (key == "Title") return l->name;
  if (const std::string t = sheets::titleValue(doc, key); !t.empty()) return t;
  if (key == "Scale") {
    std::string scale;
    for (auto& d : detailsOn(doc, id)) {
      if (!d->detail->isParallel()) continue;
      const std::string t = scaleText(*d->detail, unitToMm(doc.state().units));
      if (scale.empty()) scale = t;
      else if (scale != t) return "AS SHOWN";
    }
    if (!scale.empty()) return scale;
  }
  return "-";
}

std::optional<std::string> userField(const Document& doc, const Annotation& a, const std::string& code) {
  const auto open = code.find('(');
  std::string name = code.substr(0, open);
  std::erase(name, ' ');
  for (auto& c : name) c = char(std::tolower((unsigned char)c));
  if (name != "layoutusertext" || open == std::string::npos) return std::nullopt;
  std::string key = code.substr(open + 1, code.rfind(')') - open - 1);     // in quotes or not
  while (!key.empty() && std::strchr(" \"", key.front())) key.erase(0, 1);
  while (!key.empty() && std::strchr(" \"", key.back())) key.pop_back();
  auto page = a.styled.find("OnPage");
  LayoutId id = page == a.styled.end() ? 0 : LayoutId(std::strtoul(page->second.c_str(), nullptr, 10));
  if (!id) id = doc.view().layout;
  return userWord(doc, id, key);
}

namespace {
std::string csvCell(const std::string& s) {
  if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
  std::string o = "\"";
  for (char c : s) o += c == '"' ? std::string("\"\"") : std::string(1, c);
  return o + "\"";
}
std::vector<std::vector<std::string>> csvRows(const std::string& t) {
  std::vector<std::vector<std::string>> rows;
  std::vector<std::string> row;
  std::string cell;
  bool quoted = false, any = false;
  auto end = [&] {
    row.push_back(cell), cell.clear();
    if (any) rows.push_back(row);
    row.clear(), any = false;
  };
  for (std::size_t i = t.rfind("\xEF\xBB\xBF", 0) == 0 ? 3 : 0; i < t.size(); ++i) {
    const char c = t[i];
    if (quoted) {
      if (c != '"') cell += c;
      else if (i + 1 < t.size() && t[i + 1] == '"') cell += '"', ++i;
      else quoted = false;
    } else if (c == '"') quoted = any = true;
    else if (c == ',') row.push_back(cell), cell.clear(), any = true;
    else if (c == '\n') end();
    else if (c != '\r') cell += c, any = true;
  }
  if (any) end();
  return rows;
}
}  // namespace

std::string userTextCsv(const Document& doc) {
  std::string o = "Layout,Key,Value\r\n";
  for (auto& l : doc.state().layouts)
    for (auto& [k, v] : l.userText) o += csvCell(l.name) + "," + csvCell(k) + "," + csvCell(v) + "\r\n";
  return o;
}

int readUserTextCsv(Document& doc, const std::string& csv) {
  const auto rows = csvRows(csv);
  int n = 0;
  Transaction tx(doc, "Import layout text");
  for (std::size_t i = 0; i < rows.size(); ++i) {
    auto& w = rows[i];
    if (w.size() < 3 || (i == 0 && w[0] == "Layout" && w[1] == "Key")) continue;
    const Layout* l = byName(doc, w[0]);
    if (!l) throw GeometryError("line " + std::to_string(i + 1) + ": there is no layout called " + w[0]);
    if (w[1].empty()) continue;
    setUserText(doc, {l->id}, {{w[1], w[2]}});
    ++n;
  }
  if (!n) throw GeometryError("no lines of layout, key, value in that file");
  return n;
}

std::vector<ObjectId> addTitleBlock(Document& doc, LayoutId id) {
  const Layout* l = doc.layout(id);
  if (!l) throw GeometryError("open a layout first");
  // Inside the page's margins; without any, 20 mm on the binding side and 10 mm round.
  const bool set = l->marginLeft + l->marginRight + l->marginTop + l->marginBottom > 0;
  const double small = std::min(1.0, std::min(l->width, l->height) / 200);
  const Rect f{set ? l->marginLeft : 20 * small, set ? l->marginBottom : 10 * small, l->width - (set ? l->marginRight : 10 * small),
               l->height - (set ? l->marginTop : 10 * small)};
  if (f.width() < 60 || f.height() < 45) throw GeometryError("the page is too small for a title block");
  Transaction tx(doc, "Title block");
  std::vector<ObjectId> made;
  std::set<std::string> taken;
  for (auto& [oid, o] : doc.state().objects) taken.insert(o->groups.begin(), o->groups.end());
  std::string group = "Title block " + l->name;
  for (int i = 2; taken.count(group); ++i) group = "Title block " + l->name + " " + std::to_string(i);
  auto put = [&](Object o) {
    o.space = id, o.layer = doc.state().currentLayer, o.groups = {group};
    made.push_back(doc.add(std::move(o)));
  };
  auto line = [&](double x0, double y0, double x1, double y1, double w) {
    Object o;
    o.shape = BRepBuilderAPI_MakeEdge(gp_Pnt(x0, y0, 0), gp_Pnt(x1, y1, 0)).Edge();
    o.plot.printWidth = w;
    put(o);
  };
  auto box = [&](const Rect& r, double w) {
    Object o;
    o.shape = frameShape(r);
    o.plot.printWidth = w;
    put(o);
  };
  auto words = [&](double x, double y, double h, const std::string& t, bool bold = false, const char* align = "Left") {
    Annotation a;
    a.kind = "Text", a.text = t, a.points = {{x, y, 0}};
    char b[32];
    std::snprintf(b, sizeof b, "%g", h);
    annotation::override_(a, "TextHeight", b), annotation::override_(a, "ModelScale", "1");
    annotation::override_(a, "HorizontalAlign", align), annotation::override_(a, "VerticalAlign", "Bottom");
    if (bold) annotation::override_(a, "Bold", "Yes");
    a.styled["OnPage"] = std::to_string(id);
    annotation::resolve(doc, a);
    Object o;
    o.shape = drafting::build(a), o.annotation = a;
    put(o);
  };
  const double w = std::min(180.0, f.width()), x0 = f.x1 - w, k = w / 180;   // narrow pages get a smaller one
  auto field = [](const std::string& key) { return "%<LayoutUserText(\"" + key + "\")>%"; };
  box(f, 0.5);
  struct Cell {
    double part;                       // of the width
    std::string label, value;
    double height;
  };
  const std::vector<std::pair<double, std::vector<Cell>>> rows = {   // from the bottom up
      {7, {{0.25, "DRAWN", field("DrawnBy"), 2.2}, {0.25, "CHECKED", field("CheckedBy"), 2.2}, {0.25, "DATE", field("Date"), 2.2}, {0.25, "MATERIAL", field("Material"), 2.2}}},
      {7, {{0.25, "DRAWING NO.", field("DrawingNo"), 2.2}, {0.25, "SCALE", field("Scale"), 2.2},
           {0.25, "SHEET", "%<PageNumber()>% OF %<NumPages()>%", 2.2}, {0.25, "REVISION", field("Revision"), 2.2}}},
      {10, {{1, "DRAWING TITLE", field("Title"), 3.6}}},
      {8, {{0.62, "PROJECT", field("Project"), 2.6}, {0.38, "CLIENT", field("Client"), 2.6}}},
      {8, {{1, "", field("Company"), 3.5}}}};
  double y = f.y0;
  for (auto& [h, cells] : rows) {
    double x = x0;
    for (std::size_t i = 0; i < cells.size(); ++i) {
      auto& c = cells[i];
      const double cw = c.part * w;
      if (i) line(x, y, x, y + h * k, 0.25);
      if (c.label.empty()) words(x + cw / 2, y + 2.4 * k, c.height * k, c.value, true, "Center");
      else words(x + 1.2 * k, y + (h - 2.2) * k, 1.4 * k, c.label), words(x + 2 * k, y + 1.3 * k, c.height * k, c.value);
      x += cw;
    }
    y += h * k;
    line(x0, y, f.x1, y, &cells == &rows.back().second ? 0.5 : 0.25);
  }
  line(x0, f.y0, x0, y, 0.5);
  // The words of the page start from what there is to say about it already.
  std::map<std::string, std::string> start;
  auto offer = [&](const char* key, const std::string& v) {
    if (!v.empty() && !doc.layout(id)->userText.count(key)) start[key] = v;
  };
  if (sheets::titleValue(doc, "Date").empty()) offer("Date", sheets::dateToday());
  setUserText(doc, {id}, start);
  return made;
}

std::vector<ObjectPtr> objectsOn(const Document& doc, LayoutId id) {
  std::vector<ObjectPtr> out;
  if (id)
    for (auto& [oid, o] : doc.state().objects)
      if (o->space == id) out.push_back(o);
  return out;
}

std::vector<ObjectPtr> detailsOn(const Document& doc, LayoutId id) {
  auto v = objectsOn(doc, id);
  std::erase_if(v, [](const ObjectPtr& o) { return !o->detail; });
  return v;
}

int importFrom(Document& doc, const Document& other, const std::vector<LayoutId>& which) {
  Transaction tx(doc, "Import layouts");
  const Document::State& from = other.state();
  const double k = unitToMm(from.units) / unitToMm(doc.state().units);   // units here in one unit of theirs
  // What things are drawn with: whatever this file does not have under that name comes along.
  auto linetype = [&](const std::string& name) {
    if (name.empty() || doc.linetype(name)) return;
    if (auto* l = other.linetype(name)) doc.editState("Import layouts", [&](Document::State& s) { s.linetypes.push_back(*l); });
  };
  auto hatch = [&](const std::string& name) {
    if (name.empty() || doc.hatch(name)) return;
    if (auto* h = other.hatch(name)) doc.editState("Import layouts", [&](Document::State& s) { s.hatches.push_back(*h); });
  };
  auto section = [&](const std::optional<SectionStyle>& st) {
    if (st) hatch(st->hatch), linetype(st->boundaryLinetype);
  };
  std::map<std::string, std::string> materials;
  auto material = [&](std::string& id) {
    if (id.empty()) return;
    if (auto it = materials.find(id); it != materials.end()) return void(id = it->second);
    const std::string was = id;
    auto m = documentMaterial(other, id);
    if (!m) return;
    if (auto here = documentMaterial(doc, m->name)) {
      RenderMaterial a = *here, b = *m;
      a.id = b.id;
      if (a == b) return void(id = materials[was] = here->id);
    }
    doc.editMaterials("Import layouts", [&](Document::State& s) {
      for (auto& t : m->tex)
        if (auto p = from.pictures.find(t.image); p != from.pictures.end()) s.pictures.emplace(*p);
    });
    id = materials[was] = addMaterial(doc, *m);
  };
  std::map<LayerId, LayerId> layerMap;
  std::function<LayerId(LayerId)> mapLayer = [&](LayerId id) {
    if (auto it = layerMap.find(id); it != layerMap.end()) return it->second;
    std::string path = other.layerPath(id);
    LayerId to = doc.state().currentLayer;
    if (!path.empty()) {
      bool had = false;
      for (auto& l : doc.state().layers) had |= doc.layerPath(l.id) == path;
      Layer l = *other.layer(id);
      if (l.parent != kNoLayer) mapLayer(l.parent);     // the layers above keep their looks too
      to = doc.addLayer(path);
      if (!had) {
        l.id = to, l.name = doc.layer(to)->name, l.parent = doc.layer(to)->parent;
        material(l.material), linetype(l.linetype), section(l.section);
        doc.setLayer(l);
      }
    }
    return layerMap[id] = to;
  };
  auto mapOver = [&](const LayerOverrides& m) {
    LayerOverrides out;
    for (auto& [id, o] : m) out[mapLayer(id)] = o;
    return out;
  };
  auto looks = [&](Object& o) {
    linetype(o.plot.linetype), section(o.plot.section);
    material(o.material);
    for (auto& [face, m] : o.faceMaterials) material(m);
    if (o.drafting) hatch(o.drafting->hatch);
    if (o.annotation && !annotation::find(doc, o.annotation->style))
      if (auto* st = annotation::find(other, o.annotation->style)) annotation::put(doc, *st);
  };
  // Blocks: their definitions, with what their members are drawn with. Named as here when that name is free.
  std::map<int, int> blocks;
  std::set<int> ready;
  std::function<void(int)> prepare = [&](int id) {
    if (!ready.insert(id).second) return;
    if (auto b = ak::blocks::find(other, id))
      for (auto& m : b->objects) {
        Object c = *m;
        mapLayer(c.layer), looks(c);
        if (c.block) prepare(c.block->block);
      }
  };
  auto block = [&](int id) {
    prepare(id);
    const bool had = blocks.count(id) > 0;
    const int to = ak::blocks::bring(doc, from, id, blocks);
    if (!had && !materials.empty())
      ak::blocks::edit(doc, to, [&](BlockDef& d) {
        for (auto& m : d.objects) {
          Object c = *m;
          material(c.material);
          for (auto& [face, x] : c.faceMaterials) material(x);
          m = std::make_shared<const Object>(std::move(c));
        }
      });
    return to;
  };
  int n = 0;
  for (auto id : which) {
    auto* src = other.layout(id);
    if (!src) continue;
    Layout l = *src;
    l.name = freeName(doc, src->name);
    l.layers = mapOver(src->layers);
    doc.editState("Import layouts", [&](Document::State& s) {
      l.id = 1;
      for (auto& x : s.layouts) l.id = std::max(l.id, x.id + 1);
      s.layouts.push_back(l);
    });
    for (auto& o : objectsOn(other, id)) {
      Object c = *o;
      c.id = kNoObject;
      c.space = l.id;
      c.layer = mapLayer(o->layer);
      c.history.reset();
      looks(c);
      if (c.block) c.block->block = block(c.block->block);
      if (c.annotation) {
        Annotation& a = *c.annotation;
        a.refs.clear();                // ids of the other model
        a.ties.clear(), a.through = kNoObject;
        a.measureScale *= k;           // what it measures through a detail is in this file's unit now
        a.styled["OnPage"] = std::to_string(l.id);
        annotation::resolve(doc, a);
        c.shape = drafting::build(a);
      }
      if (c.detail) {
        c.detail->layers = mapOver(c.detail->layers);
        c.detail->hidden.clear();     // ids of the other model
        c.detail->clipping.reset();
        c.detail->target = c.detail->target * k;
        c.detail->distance *= k, c.detail->scale *= k;
      }
      doc.add(c);
    }
    ++n;
  }
  refreshTexts(doc);
  return n;
}

// ---- details ---------------------------------------------------------------------------------------

Rect frameOf(const Object& o) {
  BBox b = geom::boundingBox(o.shape, true);
  if (!b.valid()) return {};
  return {b.min.x, b.min.y, b.max.x, b.max.y};
}

TopoDS_Shape frameShape(const Rect& r) {
  return BRepBuilderAPI_MakePolygon(gp_Pnt(r.x0, r.y0, 0), gp_Pnt(r.x1, r.y0, 0), gp_Pnt(r.x1, r.y1, 0), gp_Pnt(r.x0, r.y1, 0), true).Wire();
}

bool upright(const Object& o) {
  const Rect f = frameOf(o);
  const double tol = 1e-6 * (1 + f.width() + f.height());
  for (TopExp_Explorer e(o.shape, TopAbs_VERTEX); e.More(); e.Next()) {
    const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(e.Current()));
    if (std::min(std::abs(p.X() - f.x0), std::abs(p.X() - f.x1)) > tol || std::min(std::abs(p.Y() - f.y0), std::abs(p.Y() - f.y1)) > tol) return false;
  }
  return true;
}

Axes axesOf(const DetailView& d) {
  Axes a;
  a.dir = plainDir(d);
  a.up = plainUp(d.kind, a.dir);
  if (d.roll != 0) {
    Vec3 r = a.dir.cross(a.up).normalized();
    a.up = (a.up * std::cos(rad(d.roll)) + r * std::sin(rad(d.roll))).normalized();
  }
  a.right = a.dir.cross(a.up).normalized();
  return a;
}

void setView(DetailView& d, const std::string& kind) {
  d.roll = 0;
  if (kind == "Isometric") {
    d.kind = "Perspective", d.parallel = true, d.yaw = -45, d.pitch = 35.264389682754654;
    return;
  }
  d.kind = kind;
  d.parallel = kind != "Perspective";
  if (kind == "Perspective") d.yaw = -60, d.pitch = 30, d.fov = 35;
}

void setDirection(DetailView& d, const Vec3& dirIn, const Vec3& upIn, bool parallel) {
  Vec3 dir = dirIn.normalized(), up = (upIn - dir * upIn.dot(dir)).normalized();
  d.parallel = parallel;
  d.kind = "Perspective";
  if (parallel)
    for (const char* k : {"Top", "Bottom", "Front", "Back", "Right", "Left"}) {
      DetailView t;
      t.kind = k;
      if ((plainDir(t) - dir).length() < 1e-7) d.kind = k;
    }
  if (d.kind == "Perspective") {
    d.pitch = std::asin(std::clamp(-dir.z, -1.0, 1.0)) * 180 / kPi;
    if (std::abs(dir.z) < 1 - 1e-12) d.yaw = std::atan2(-dir.y, -dir.x) * 180 / kPi;
  }
  Vec3 u = plainUp(d.kind, plainDir(d)), r = plainDir(d).cross(u).normalized();
  d.roll = std::atan2(up.dot(r), up.dot(u)) * 180 / kPi;
  if (std::abs(d.roll) < 1e-7) d.roll = 0;
}

const std::vector<UsualScale>& metricScales() {
  static const std::vector<UsualScale> v = [] {
    std::vector<UsualScale> o;
    for (double k : {100.0, 50.0, 20.0, 10.0, 5.0, 2.0}) o.push_back({std::to_string(int(k)) + ":1", 1 / k});
    for (double k : {1.0, 2.0, 2.5, 5.0, 10.0, 15.0, 20.0, 25.0, 30.0, 40.0, 50.0, 75.0, 100.0, 125.0, 150.0, 200.0, 250.0, 300.0, 400.0, 500.0, 750.0, 1000.0, 1250.0, 1500.0,
                     2000.0, 2500.0, 5000.0, 10000.0}) {
      char b[24];
      std::snprintf(b, sizeof b, "1:%g", k);
      o.push_back({b, k});
    }
    return o;
  }();
  return v;
}

const std::vector<UsualScale>& imperialScales() {
  static const std::vector<UsualScale> v = {
      {"3\" = 1'-0\"", 4},      {"1 1/2\" = 1'-0\"", 8}, {"1\" = 1'-0\"", 12},    {"3/4\" = 1'-0\"", 16},  {"1/2\" = 1'-0\"", 24}, {"3/8\" = 1'-0\"", 32},
      {"1/4\" = 1'-0\"", 48},   {"3/16\" = 1'-0\"", 64}, {"1/8\" = 1'-0\"", 96},  {"3/32\" = 1'-0\"", 128}, {"1/16\" = 1'-0\"", 192}, {"1/32\" = 1'-0\"", 384},
      {"1\" = 10'", 120},       {"1\" = 20'", 240},      {"1\" = 30'", 360},      {"1\" = 40'", 480},      {"1\" = 50'", 600},      {"1\" = 60'", 720},
      {"1\" = 100'", 1200}};
  return v;
}

double readScale(const std::string& text) {
  // Inches in "1'-6\"", "1 1/2\"", "1/4" (inches unless a foot mark follows).
  auto inches = [](const std::string& s) {
    double total = 0;
    bool any = false;
    for (std::size_t i = 0; i < s.size();) {
      if (std::isdigit((unsigned char)s[i]) || s[i] == '.') {
        std::size_t used = 0;
        double v = 0;
        try {
          v = std::stod(s.substr(i), &used);
        } catch (const std::exception&) {
          return 0.0;
        }
        i += used;
        if (i < s.size() && s[i] == '/') {
          double d = 0;
          try {
            d = std::stod(s.substr(++i), &used);
          } catch (const std::exception&) {
            return 0.0;
          }
          if (d == 0) return 0.0;
          v /= d, i += used;
        }
        any = true;
        if (i < s.size() && s[i] == '\'' && !(i + 1 < s.size() && s[i + 1] == '\'')) total += v * 12, ++i;
        else total += v;
      } else if (std::string(" \"-'").find(s[i]) != std::string::npos) {
        ++i;
      } else {
        return 0.0;
      }
    }
    return any ? total : 0.0;
  };
  auto number = [](const std::string& s) {
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    while (end && *end == ' ') ++end;
    return end && end != s.c_str() && !*end && std::isfinite(v) ? v : 0.0;
  };
  double k = 0;
  if (auto e = text.find('='); e != std::string::npos) {
    const double a = inches(text.substr(0, e)), b = inches(text.substr(e + 1));
    k = a > 0 ? b / a : 0;
  } else if (auto c = text.find(':'); c != std::string::npos) {
    const double a = number(text.substr(0, c)), b = number(text.substr(c + 1));
    k = a > 0 ? b / a : 0;
  } else {
    k = number(text);
  }
  return k > 0 && std::isfinite(k) ? k : 0;
}

double niceScale(double s) {
  static const double steps[] = {1, 2, 2.5, 5, 10, 20, 25, 50, 75, 100, 150, 200, 250, 500, 1000, 1250, 2000, 2500, 5000, 10000};
  if (s <= 1)
    for (double e : {100.0, 50.0, 20.0, 10.0, 5.0, 2.0})
      if (1 / e >= s - 1e-12) return 1 / e;
  for (double v : steps)
    if (v >= s - 1e-9) return v;
  return std::ceil(s / 10000) * 10000;
}

namespace {
// Is an object of the model seen in a detail with this view, whether or not the detail is on its page yet?
bool seenIn(const Document& doc, const DetailView& d, const Object& o) {
  if (o.space != 0 || o.hidden || o.detail || d.hidden.count(o.id) || clip::isClippingPlane(o)) return false;
  int guard = 0;
  for (auto* l = doc.layer(o.layer); l && guard++ < 64; l = l->parent == kNoLayer ? nullptr : doc.layer(l->parent)) {
    if (!l->visible) return false;
    if (auto it = d.layers.find(l->id); it != d.layers.end() && it->second.visible && !*it->second.visible) return false;
  }
  return true;
}
}  // namespace

void fit(const Document& doc, DetailView& d, double w, double h) {
  Axes a = axesOf(d);
  BBox all;
  double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
  for (auto& [id, o] : doc.state().objects) {
    if (!seenIn(doc, d, *o)) continue;
    BBox b = geom::boundingBox(o->shape);
    if (!b.valid()) continue;
    all.add(b);
    for (int i = 0; i < 8; ++i) {
      Vec3 p{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
      double u = p.dot(a.right), v = p.dot(a.up);
      u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
    }
  }
  if (!all.valid()) return;
  Vec3 c = all.center();
  // Middle of what is seen, at the depth of the model's middle.
  d.target = c + a.right * ((u0 + u1) / 2 - c.dot(a.right)) + a.up * ((v0 + v1) / 2 - c.dot(a.up));
  double need = std::max((u1 - u0) / std::max(w * 0.92, 1.0), (v1 - v0) / std::max(h * 0.92, 1.0));
  const double mm = unitToMm(doc.state().units);  // d.scale is model units per mm of paper
  d.scale = (need > 0 ? niceScale(need * mm) : 1) / mm;
  double r = std::max(all.diagonal() / 2, 1e-3);
  d.distance = r * 1.1 / std::sin(rad(d.fov) / 2) / std::min(1.0, w / std::max(h, 1e-9));
}

std::string scaleText(const DetailView& d, double unitMm) {
  if (!d.isParallel()) return "NTS";
  char b[48];
  const double n = d.scale * unitMm;
  if (n >= 1 - 1e-12) std::snprintf(b, sizeof b, "1:%.6g", n);
  else std::snprintf(b, sizeof b, "%.6g:1", 1 / n);
  return b;
}

namespace {
// Model mm at the target for one mm of page.
double perPage(const DetailView& d, const Rect& f) {
  if (d.isParallel()) return d.scale;
  return 2 * d.distance * std::tan(rad(d.fov) / 2) / std::max(f.height(), 1e-9);
}
}  // namespace

Vec3 toModel(const Object& o, double x, double y) {
  Rect f = frameOf(o);
  Axes a = axesOf(*o.detail);
  double k = perPage(*o.detail, f);
  return o.detail->target + a.right * ((x - f.cx()) * k) + a.up * ((y - f.cy()) * k);
}

bool toPage(const Object& o, const Vec3& p, double& x, double& y) {
  Rect f = frameOf(o);
  Axes a = axesOf(*o.detail);
  Vec3 d = p - o.detail->target;
  double k = 1 / perPage(*o.detail, f);
  if (!o.detail->isParallel()) {
    double z = o.detail->distance + d.dot(a.dir);
    if (z < o.detail->distance * 1e-3) return false;
    k *= o.detail->distance / z;
  }
  x = f.cx() + d.dot(a.right) * k;
  y = f.cy() + d.dot(a.up) * k;
  return true;
}

ObjectPtr detailAt(const Document& doc, LayoutId id, double x, double y) {
  ObjectPtr best;
  double bestD = 1e300;
  for (auto& o : detailsOn(doc, id)) {
    if (!doc.isVisible(*o, {id, 0})) continue;
    Rect f = frameOf(*o);
    if (!f.contains(x, y)) continue;
    // Among details that overlap, the one whose middle is nearest, as in Rhino.
    double d = std::hypot(x - f.cx(), y - f.cy());
    if (d < bestD) bestD = d, best = o;
  }
  return best;
}

ObjectId addDetail(Document& doc, LayoutId id, const Rect& r0, const std::string& kind, double scale) {
  if (!doc.layout(id)) throw GeometryError("open a layout first: details sit on a page");
  Rect r{std::min(r0.x0, r0.x1), std::min(r0.y0, r0.y1), std::max(r0.x0, r0.x1), std::max(r0.y0, r0.y1)};
  if (r.width() < 1 || r.height() < 1) throw GeometryError("a detail must be at least 1 mm wide and high");
  Object o;
  o.shape = frameShape(r);
  o.space = id;
  o.layer = doc.state().currentLayer;
  DetailView d;
  setView(d, kind);
  d.title = kind;
  for (auto& l : doc.state().layers)
    if (!l.newDetailOn) d.layers[l.id].visible = false;
  fit(doc, d, r.width(), r.height());
  if (scale > 0) d.scale = scale;
  if (!d.isParallel()) d.display = "Shaded";
  o.detail = d;
  return doc.add(o);
}

ObjectId addProjectedDetail(Document& doc, ObjectId from, double x, double y, bool thirdAngle) {
  auto src = doc.get(from);
  if (!src || !src->detail) throw GeometryError("that is not a detail");
  const DetailView& v = *src->detail;
  if (!v.isParallel()) throw GeometryError("only a parallel view has views beside it");
  const Layout* page = doc.layout(src->space);
  if (!page) throw GeometryError("that detail is not on a page");
  const Rect f = frameOf(*src);
  // Which side: the one the point is farthest out on.
  const double dx = std::max({x - f.x1, f.x0 - x, 0.0}), dy = std::max({y - f.y1, f.y0 - y, 0.0});
  if (dx <= 0 && dy <= 0) throw GeometryError("pick a place beside the detail: right, left, above or below it");
  const bool sideways = dx >= dy;
  const double sign = sideways ? (x > f.cx() ? 1 : -1) : (y > f.cy() ? 1 : -1);
  const Axes a = axesOf(v);
  // Third angle: a view stands on the side it is seen from. First angle: on the far side.
  const double way = (thirdAngle ? -1 : 1) * sign;
  DetailView n = v;
  setDirection(n, (sideways ? a.right : a.up) * way, sideways ? a.up : a.dir * -way, true);
  n.title = n.kind == "Perspective" ? "Projected" : n.kind;
  const Axes b = axesOf(n);
  // As wide (or high) as the model needs at this scale, and in line with the first detail the other way.
  double lo = 1e300, hi = -1e300;
  const Vec3 along = sideways ? b.right : b.up;
  for (auto& [id, o] : doc.state().objects) {
    if (!seenIn(doc, v, *o)) continue;
    const BBox box = geom::boundingBox(o->shape);
    if (!box.valid()) continue;
    for (int i = 0; i < 8; ++i) {
      const double t = Vec3{i & 1 ? box.max.x : box.min.x, i & 2 ? box.max.y : box.min.y, i & 4 ? box.max.z : box.min.z}.dot(along);
      lo = std::min(lo, t), hi = std::max(hi, t);
    }
  }
  const double same = sideways ? f.width() : f.height();
  double size = hi >= lo ? (hi - lo) / v.scale / 0.92 + 4 : same;
  if (hi >= lo) n.target = n.target + along * ((lo + hi) / 2 - n.target.dot(along));
  // Beside the first one with a gap, and on the page.
  const double gap = 2, edge = sideways ? (sign > 0 ? f.x1 : f.x0) : (sign > 0 ? f.y1 : f.y0);
  double c = sideways ? x : y;
  const double room = sign > 0 ? (sideways ? page->width : page->height) - edge - gap : edge - gap;
  if (room < 5) throw GeometryError("there is no room on that side of the detail");
  size = std::clamp(size, 5.0, room);
  const double inner = edge + sign * (gap + size / 2), outer = edge + sign * (gap + room - size / 2);
  c = std::clamp(c, std::min(inner, outer), std::max(inner, outer));
  Object o = *src;
  o.id = kNoObject, o.name.clear(), o.groups.clear(), o.history.reset();
  n.locked = false;
  o.detail = n;
  o.shape = frameShape(sideways ? Rect{c - size / 2, f.y0, c + size / 2, f.y1} : Rect{f.x0, c - size / 2, f.x1, c + size / 2});
  return doc.add(o);
}

namespace {
// `width` by `height` of the model inside a frame, at a usual scale.
void showIn(const Document& doc, DetailView& d, const Rect& f, double width, double height) {
  if (d.isParallel()) {
    const double mm = unitToMm(doc.state().units);
    d.scale = niceScale(std::max({width / std::max(f.width(), 1e-9), height / std::max(f.height(), 1e-9), 1e-9}) * mm) / mm;
  } else if (f.width() / std::max(f.height(), 1e-9) < width / std::max(height, 1e-9)) {
    // A narrower frame than the view: open the lens, so that its sides are not cut.
    d.fov = std::min(150.0, 2 * std::atan(std::tan(rad(d.fov) / 2) * (width / std::max(height, 1e-9)) * f.height() / std::max(f.width(), 1e-9)) * 180 / kPi);
  }
}
}  // namespace

ObjectId addViewDetail(Document& doc, LayoutId id, DetailView view, double width, double height) {
  const Layout* l = doc.layout(id);
  if (!l) throw GeometryError("open a layout first: details sit on a page");
  // Up to two thirds of the page, shaped like the view.
  const double k = std::min(l->width / std::max(width, 1e-9), l->height / std::max(height, 1e-9)) * 2 / 3;
  const double w = std::max(1.0, width * k), h = std::max(1.0, height * k), cx = l->width / 2, cy = l->height / 2;
  const Rect f{cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2};
  showIn(doc, view, f, width, height);
  if (view.title.empty()) view.title = view.kind;
  for (auto& x : doc.state().layers)
    if (!x.newDetailOn) view.layers[x.id].visible = false;
  Object o;
  o.shape = frameShape(f), o.space = id, o.layer = doc.state().currentLayer, o.detail = view;
  return doc.add(o);
}

void setDetailView(Document& doc, ObjectId id, DetailView view, double width, double height) {
  auto o = doc.get(id);
  if (!o || !o->detail) throw GeometryError("that is not a detail");
  if (o->detail->locked) throw GeometryError("the detail is locked; DetailUnlock frees it");
  showIn(doc, view, frameOf(*o), width, height);
  editDetail(doc, id, "View to detail", [&](DetailView& d) {
    d.kind = view.kind, d.target = view.target, d.distance = view.distance, d.yaw = view.yaw, d.pitch = view.pitch, d.roll = view.roll;
    d.fov = view.fov, d.parallel = view.parallel, d.scale = view.scale;
  });
}

namespace {
// Dimensions on the page that measure the model through a detail: when its view moves or its scale changes
// they stay on the points they measure, and go on reading the model's lengths.
void followDetail(Document& doc, const Object& was, const Object& now) {
  const DetailView &a = *was.detail, &b = *now.detail;
  if (!a.isParallel() || !b.isParallel()) return;
  const Axes x = axesOf(a), y = axesOf(b);
  const bool same = (x.dir - y.dir).length() < 1e-9 && (x.up - y.up).length() < 1e-9;
  if (a.scale == b.scale && (!same || a.target == b.target)) return;
  const Rect f = frameOf(was);
  for (auto& o : objectsOn(doc, was.space)) {
    if (!o->annotation || !drafting::isDimension(*o->annotation) || o->annotation->kind == "Angle") continue;
    const Annotation& n = *o->annotation;
    if (std::abs(n.measureScale - a.scale) > 1e-9 * a.scale) continue;
    const std::size_t measured = std::min<std::size_t>(n.points.size(), n.kind == "ArcLength" ? 3 : 2);
    if (std::any_of(n.points.begin(), n.points.begin() + long(measured), [&](const Vec3& p) { return !f.contains(p.x, p.y) || detailAt(doc, was.space, p.x, p.y)->id != now.id; })) continue;
    Object c = *o;
    Annotation& m = *c.annotation;
    m.measureScale = b.scale;
    if (same) {
      Vec3 shift;
      for (std::size_t i = 0; i < measured; ++i) {
        double px, py;
        toPage(now, toModel(was, n.points[i].x, n.points[i].y), px, py);
        m.points[i] = {px, py, n.points[i].z};
        shift = shift + (m.points[i] - n.points[i]) * (1.0 / double(measured));
      }
      // The line and the text keep their distance on paper; a point that only gives a direction goes with the first.
      const Vec3 first = m.points[0] - n.points[0];
      for (std::size_t i = measured; i < m.points.size(); ++i)
        m.points[i] = n.points[i] + ((n.kind == "Rotated" || n.kind == "Ordinate") && i == 3 ? first : shift);
      if (m.textAt) m.textAt = *n.textAt + shift;
    }
    m.styled["OnPage"] = std::to_string(was.space);
    annotation::resolve(doc, m);
    c.shape = drafting::build(m);
    doc.replace(o->id, c);
  }
}
}  // namespace

void editDetail(Document& doc, ObjectId id, const std::string& label, const std::function<void(DetailView&)>& f) {
  auto src = doc.get(id);
  if (!src || !src->detail) throw GeometryError("that is not a detail");
  Object o = *src;
  f(*o.detail);
  if (*o.detail == *src->detail) return;
  Transaction tx(doc, label);
  followDetail(doc, *src, o);
  doc.replace(id, o);
}

}  // namespace ak::layouts
