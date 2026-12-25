#include <akriti/draft/file.hpp>
#include <akriti/draft/geom2d.hpp>

#include <akriti/draft/constrain.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/draft/display.hpp>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include <stb_image_write.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <set>

#if defined(__APPLE__)
#include <xlocale.h>

#include <cstdlib>
#endif

namespace ak::draft {

bool savePng(const Bitmap& b, const std::string& path) {
  std::ofstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
  if (!f || b.w < 1 || b.h < 1) return false;
  auto put = [](void* to, void* data, int n) { static_cast<std::ofstream*>(to)->write(static_cast<const char*>(data), n); };
  return stbi_write_png_to_func(put, &f, b.w, b.h, 4, b.rgba.data(), b.w * 4) && f.flush();
}
std::string pngBytes(const Bitmap& b) {
  std::string s;
  auto put = [](void* to, void* data, int n) { static_cast<std::string*>(to)->append(static_cast<const char*>(data), std::size_t(n)); };
  if (b.w < 1 || b.h < 1 || !stbi_write_png_to_func(put, &s, b.w, b.h, 4, b.rgba.data(), b.w * 4)) s.clear();
  return s;
}

namespace {
// Tabs separate fields, so tabs, line ends and backslashes inside text are written \t \n \\.
std::string esc(const std::string& s) {
  std::string o;
  o.reserve(s.size());
  for (char c : s) {
    if (c == '\\') o += "\\\\";
    else if (c == '\t') o += "\\t";
    else if (c == '\n') o += "\\n";
    else if (c != '\r') o += c;
  }
  return o;
}
std::string unesc(std::string_view s) {
  std::string o;
  o.reserve(s.size());
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 1 < s.size()) { char c = s[++i]; o += c == 't' ? '\t' : c == 'n' ? '\n' : c; }
    else o += s[i];
  }
  return o;
}
void put(std::string& o, double v) {
  char b[40];
  auto r = std::to_chars(b, b + sizeof b, v == 0 ? 0.0 : v);
  o.append(b, r.ptr);
}
double num(std::string_view s) {
  double v = 0;
  if (!s.empty() && s[0] == '+') s.remove_prefix(1);
#if defined(__APPLE__)
  // Apple's C++ library cannot read decimal numbers with from_chars before macOS 26.
  v = strtod_l(std::string(s).c_str(), nullptr, nullptr);  // no locale: a dot is the decimal point
#else
  std::from_chars(s.data(), s.data() + s.size(), v);
#endif
  return std::isfinite(v) ? v : 0;
}
int whole(std::string_view s) { double v = num(s); return std::fabs(v) < 2e9 ? int(v) : 0; }
std::vector<std::string_view> split(std::string_view s, char c) {
  std::vector<std::string_view> o;
  for (std::size_t a = 0;;) {
    std::size_t e = s.find(c, a);
    o.push_back(s.substr(a, e == std::string_view::npos ? std::string_view::npos : e - a));
    if (e == std::string_view::npos) return o;
    a = e + 1;
  }
}
std::string color(const std::optional<std::uint32_t>& c) { return c ? std::to_string(*c) : "-"; }

struct Row {
  std::string& o;
  explicit Row(std::string& out, const char* tag) : o(out) { o += tag; }
  Row& operator<<(double v) { o += '\t'; put(o, v); return *this; }
  Row& operator<<(int v) { o += '\t'; o += std::to_string(v); return *this; }
  Row& operator<<(bool v) { o += v ? "\t1" : "\t0"; return *this; }
  Row& operator<<(const std::string& s) { o += '\t'; o += esc(s); return *this; }
  ~Row() { o += '\n'; }
};

void vertices(std::string& o, const std::vector<Vertex>& v) {
  bool first = true;
  for (auto& q : v) {
    if (!first) o += ';';
    first = false;
    put(o, q.p.x); o += ','; put(o, q.p.y);
    if (q.bulge != 0 || q.w0 != 0 || q.w1 != 0) { o += ','; put(o, q.bulge); }
    if (q.w0 != 0 || q.w1 != 0) { o += ','; put(o, q.w0); o += ','; put(o, q.w1); }
  }
}
std::vector<Vertex> vertices(std::string_view s) {
  std::vector<Vertex> v;
  if (s.empty()) return v;
  for (auto q : split(s, ';')) {
    auto n = split(q, ',');
    Vertex k;
    if (n.size() > 1) k.p = {num(n[0]), num(n[1])};
    if (n.size() > 2) k.bulge = num(n[2]);
    if (n.size() > 4) k.w0 = num(n[3]), k.w1 = num(n[4]);
    v.push_back(k);
  }
  return v;
}
void numbers(std::string& o, const std::vector<double>& v) { for (std::size_t i = 0; i < v.size(); ++i) { if (i) o += ','; put(o, v[i]); } }
std::vector<double> numbers(std::string_view s) {
  std::vector<double> v;
  if (!s.empty()) for (auto q : split(s, ',')) v.push_back(num(q));
  return v;
}

bool formatted(EType t) { return t == EType::Text || t == EType::MText || t == EType::Dimension || t == EType::Leader; }

void write(std::string& o, const Entity& e, const std::string& picture = "", const std::string& around = "", const std::string& own = "", const std::string& codes = "", const P2* start = nullptr) {
  static const Entity d;
  o += "E\t";
  o += typeName(e.type);
  auto S = [&](const char* k, const std::string& v, const std::string& def) { if (v != def) { o += '\t'; o += k; o += '='; o += esc(v); } };
  auto N = [&](const char* k, double v, double def) { if (v != def) { o += '\t'; o += k; o += '='; put(o, v); } };
  auto I = [&](const char* k, int v, int def) { if (v != def) { o += '\t'; o += k; o += '='; o += std::to_string(v); } };
  S("h", e.handle, ""); S("sp", e.space, ""); S("la", e.props.layer, "0"); I("co", e.props.color, kByLayer);
  if (e.props.trueColor) { o += "\ttc="; o += std::to_string(*e.props.trueColor); }
  N("hz", e.lift, 0);
  S("lt", e.props.linetype, "ByLayer"); N("ls", e.props.ltscale, 1); I("lw", e.props.lineweight, kLwByLayer); I("tp", e.props.transparency, -1);
  o += "\tv=";
  vertices(o, e.v);
  I("cl", e.closed, 0); N("r", e.radius, 0); N("a0", e.a0, d.a0); N("a1", e.a1, d.a1);
  if (!(e.major == d.major)) { o += "\tmj="; put(o, e.major.x); o += ','; put(o, e.major.y); }
  N("ra", e.ratio, 1); I("dg", e.degree, 3);
  if (!e.knots.empty()) o += "\tkn=", numbers(o, e.knots);
  if (!e.weights.empty()) o += "\two=", numbers(o, e.weights);
  if (!e.fit.empty()) { o += "\tft="; std::vector<Vertex> f; for (P2 p : e.fit) f.push_back({p}); vertices(o, f); }
  if (formatted(e.type)) {
    // Text goes out with its formatting codes; the plain words only when the codes cannot give them.
    const bool multi = e.type != EType::Text;
    const std::string raw = !e.raw.empty() && plainText(e.raw, multi) == e.text ? e.raw : rawText(e.text, multi);
    S("rw", raw, "");
    if (plainText(raw, multi) != e.text) S("tx", e.text, "");
  } else S("tx", e.text, "");
  S("fd", e.field, "");
  S("st", e.style, "Standard"); N("ht", e.height, d.height); N("ro", e.rotation, 0); N("wf", e.widthFactor, 1); N("bw", e.boxWidth, 0); I("at", e.attach, 1);
  S("pt", e.pattern, "SOLID"); N("ps", e.patternScale, 1); N("pa", e.patternAngle, 0);
  for (auto& l : e.loops) { o += "\tlo="; vertices(o, l); }
  for (auto& l : e.patternLines) {
    o += "\tpl=";
    std::vector<double> n{l.angle, l.origin.x, l.origin.y, l.step.x, l.step.y};
    n.insert(n.end(), l.dashes.begin(), l.dashes.end());
    numbers(o, n);
  }
  S("bl", picture.empty() ? e.block : picture, ""); N("sx", e.sx, 1); N("sy", e.sy, 1); S("dm", e.dim, ""); S("gr", e.group, ""); S("ov", own, ""); S("oc", codes, ""); S("so", around, "");
  if (start) { o += "\tbp="; put(o, start->x); o += ','; put(o, start->y); }
  o += '\n';
  for (auto& a : e.attribs) Row(o, "A") << a.tag << a.value << a.pos.x << a.pos.y << a.height << a.rotation << a.field;
}

// Arrows as earlier versions and the DWG helper call them.
std::string arrowName(const std::string& n) { return n == "Closed" || n.empty() ? "Triangle" : n == "Open" ? "OpenArrow" : n; }

std::optional<Entity> read(const std::vector<std::string_view>& f) {
  if (f.size() < 2) return {};
  auto t = typeFromName(std::string(f[1]));
  if (!t) return {};
  Entity e;
  e.type = *t;
  for (std::size_t i = 2; i < f.size(); ++i) {
    auto q = f[i].find('=');
    if (q == std::string_view::npos || q == 0 || q > 2) continue;
    auto k = f[i].substr(0, q), v = f[i].substr(q + 1);
    auto is = [&](const char* n) { return k == n; };
    if (is("v")) e.v = vertices(v);
    else if (is("la")) e.props.layer = unesc(v);
    else if (is("co")) e.props.color = std::clamp(whole(v), 0, 256);
    else if (is("tc")) e.props.trueColor = std::uint32_t(num(v)) & 0xFFFFFF;
    else if (is("lt")) e.props.linetype = unesc(v);
    else if (is("ls")) e.props.ltscale = num(v) > 0 ? num(v) : 1;
    else if (is("lw")) e.props.lineweight = whole(v);
    else if (is("tp")) e.props.transparency = std::clamp(whole(v), -1, 90);
    else if (is("h")) e.handle = unesc(v);
    else if (is("hz")) e.lift = num(v);
    else if (is("sp")) e.space = unesc(v);
    else if (is("cl")) e.closed = whole(v) != 0;
    else if (is("r")) e.radius = num(v);
    else if (is("a0")) e.a0 = num(v);
    else if (is("a1")) e.a1 = num(v);
    else if (is("mj")) { auto n = numbers(v); if (n.size() > 1) e.major = {n[0], n[1]}; }
    else if (is("ra")) e.ratio = num(v);
    else if (is("dg")) e.degree = std::clamp(whole(v), 1, 25);
    else if (is("kn")) e.knots = numbers(v);
    else if (is("wo")) e.weights = numbers(v);
    else if (is("ft")) { for (auto& p : vertices(v)) e.fit.push_back(p.p); }
    else if (is("tx")) e.text = unesc(v);
    else if (is("fd")) e.field = unesc(v);
    else if (is("rw")) e.raw = unesc(v);
    else if (is("st")) e.style = unesc(v);
    else if (is("ht")) e.height = num(v);
    else if (is("ro")) e.rotation = num(v);
    else if (is("wf")) e.widthFactor = num(v) > 0 ? num(v) : 1;
    else if (is("bw")) e.boxWidth = num(v);
    else if (is("at")) e.attach = std::clamp(whole(v), 0, 9);
    else if (is("pt")) e.pattern = unesc(v);
    else if (is("ps")) e.patternScale = num(v);
    else if (is("pa")) e.patternAngle = num(v);
    else if (is("lo")) e.loops.push_back(vertices(v));
    else if (is("pl")) {
      auto n = numbers(v);
      if (n.size() < 5) continue;
      HatchLine l{n[0], {n[1], n[2]}, {n[3], n[4]}, {}};
      l.dashes.assign(n.begin() + 5, n.end());
      e.patternLines.push_back(l);
    } else if (is("bl")) e.block = unesc(v);
    else if (is("sx")) e.sx = num(v);
    else if (is("sy")) e.sy = num(v);
    else if (is("dm")) e.dim = unesc(v);
    else if (is("gr")) e.group = unesc(v);
    else if (is("ov") && e.type == EType::Hatch) {
      for (auto q : split(v, ';')) {
        const std::string one(q);
        int r, g, b;
        if (std::sscanf(one.c_str(), "Background=%d,%d,%d", &r, &g, &b) == 3 && (r | g | b) >= 0 && (r | g | b) < 256) e.own["Background"] = one.substr(11);
        else if (one == "Islands=Ignore" || one == "Islands=Nested") e.own["Islands"] = one.substr(8);
      }
    }
    else if (is("ov")) { for (auto& [n, w] : readSettings(unesc(v))) e.own[n] = w; }
    else if (is("oc")) e.own["codes"] = unesc(v);            // worked out once the styles are known
  }
  if (formatted(e.type) && !e.raw.empty()) {
    const bool multi = e.type != EType::Text;
    if (e.text.empty()) e.text = plainText(e.raw, multi);
    if (rawText(e.text, multi) == e.raw) e.raw.clear();     // no formatting in it
  }
  // Refuse what cannot be drawn, so nothing later has to check.
  const std::size_t need = e.type == EType::Line || e.type == EType::XLine || e.type == EType::Ray || e.type == EType::Polyline || e.type == EType::Leader || e.type == EType::Viewport ? 2
                           : e.type == EType::Solid || e.type == EType::Wipeout || e.type == EType::Image || e.type == EType::Dimension ? 3 : e.type == EType::Hatch ? 0 : 1;
  if (e.v.size() < need && !(e.type == EType::Spline && e.fit.size() > 1)) return {};
  if ((e.type == EType::Circle || e.type == EType::Arc) && !(e.radius > 0)) return {};
  if (e.type == EType::Ellipse && (!(e.ratio > 0) || e.major.len() <= 0)) return {};
  if (e.type == EType::Hatch && e.loops.empty()) return {};
  if (e.type == EType::Spline && !e.v.empty() && e.knots.size() != e.v.size() + std::size_t(e.degree) + 1) return {};
  if (!e.weights.empty() && e.weights.size() != e.v.size()) e.weights.clear();
  if (e.type == EType::Spline && e.v.empty()) { auto s = splineThrough(e.fit, e.closed); s.props = e.props; s.handle = e.handle; s.space = e.space; return s; }
  return e;
}
}  // namespace

std::string writeDrawing(const MemDb& db, bool pictures, const std::string& folder) {
  std::string o = "AKRITI-DRAWING\t1\n";
  const Tables& t = db.tables();
  Row(o, "U") << t.lunits << t.luprec << t.aunits << t.auprec << t.insunits << t.ltscale << t.textHeight << t.pointMode << t.pointSize << t.current.layer << t.textStyle << t.dimStyle << t.current.color << color(t.current.trueColor)
              << t.current.linetype << t.current.lineweight << t.current.ltscale << t.metric << t.tableObjects;
  for (auto& l : t.linetypes) { std::string d; numbers(d, l.dashes); Row(o, "T") << l.name << d << l.description; }
  for (auto& l : t.layers) Row(o, "L") << l.name << l.color << color(l.trueColor) << l.linetype << l.lineweight << l.on << l.frozen << l.locked << l.plot << l.transparency << l.description;
  for (auto& s : t.textStyles) Row(o, "S") << s.name << s.font << s.height << s.widthFactor << s.oblique;
  for (auto& s : t.dimStyles) Row(o, "D") << s.name << s.textStyle << s.scale << s.arrow << s.text << s.gap << s.extOffset << s.extBeyond << s.lfac << s.baseline << s.units << s.precision << s.prefix << s.suffix << s.arrowType << s.textAbove << s.textAligned << s.zeroTrail
      << (pictures ? writeCodes(dimCodes(s, t)) : "") << writeSettings(pictures ? dwgCannot(s.more) : s.more) << (pictures ? "" : s.came);
  for (auto& l : t.layouts) Row(o, "P") << l.name << l.width << l.height << l.margin << l.paper << l.plotStyle << l.unit << l.ox << l.oy;
  Row(o, "G") << t.limLo.x << t.limLo.y << t.limHi.x << t.limHi.y << t.mlineStyle << t.leaderStyle;
  if (!t.ucs.plain()) Row(o, "C") << t.ucs.name << t.ucs.origin.x << t.ucs.origin.y << t.ucs.angle;
  for (auto& u : t.ucss) Row(o, "N") << u.name << u.origin.x << u.origin.y << u.angle;
  for (auto& v : t.views) Row(o, "V") << v.name << v.space << v.center.x << v.center.y << v.width << v.height << v.angle;
  for (auto& m : t.mlineStyles) {
    std::string d;
    for (auto& l : m.lines) { if (!d.empty()) d += ';'; put(d, l.offset); d += "," + std::to_string(l.color) + "," + l.linetype; }
    Row(o, "M") << m.name << m.description << d << m.caps;
  }
  for (auto& [n, ls] : t.layerStates) for (auto& l : ls) Row(o, "Y") << n << l.name << l.color << color(l.trueColor) << l.linetype << l.lineweight << l.on << l.frozen << l.locked << l.plot << l.transparency;
  // Dimensions with no picture of their own get one, as other programs show exactly that.
  std::string after;
  int drawn = 0;
  // What a hatch follows: by handle, or by its place in the list of objects when it has none yet.
  std::unordered_map<Id, std::size_t> place;
  for (Id i : db.orderOf("")) place.emplace(i, place.size());
  for (auto& l : t.layouts) for (Id i : db.orderOf(l.name)) place.emplace(i, place.size());
  for (auto& p : t.parameters) Row(o, "Q") << p.name << p.worth << p.value;
  for (auto& c : t.constraints) {
    std::string at, extra;
    for (auto& r : c.at) if (auto* q = db.get(r.id); q && place.count(r.id)) at += (at.empty() ? "" : ";") + (q->handle.empty() ? std::to_string(place[r.id]) : "#" + q->handle) + ":" + std::to_string(r.part);
    numbers(extra, c.extra);
    Row(o, "K") << c.kind << c.name << c.worth << c.value << c.where.x << c.where.y << at << extra;
  }
  auto around = [&](const Entity& e) {
    std::string so;
    if (e.type == EType::Hatch && e.sources.empty() && !e.handle.empty()) return std::string("-");   // follows nothing, whatever the file says
    for (Id i : e.sources) if (auto* q = db.get(i); q && place.count(i)) so += (so.empty() ? "" : ",") + (q->handle.empty() ? std::to_string(place[i]) : "#" + q->handle);
    return so;
  };
  auto each = [&](std::string& to, const Entity& e) {
    // Its own settings: a DWG takes those it has numbers for.
    const std::string codes = pictures && e.type != EType::Hatch ? writeCodes(ownCodes(e, t)) : "", own = writeSettings(pictures ? dwgCannot(e.own) : e.own);
    if (pictures && e.type == EType::Leader && e.height <= 0) {
      Entity q = e;
      q.height = dimNumber(e, t, "TextHeight") * dimNumber(e, t, "ModelScale") / (e.space.empty() ? drawingMm(t) : 1);
      return write(to, q, "", &to == &after ? around(e) : "", own, codes);
    }
    if (pictures && e.attach > 0 && (e.type == EType::Text || e.type == EType::AttDef)) {
      // Other programs take the place of the first letter as it is in the file.
      const auto l = layoutText(e, t);
      const P2 at = l.lines.empty() ? e.p() : l.place(P2{l.lines[0].x, l.lines[0].y});
      return write(to, e, "", "", own, codes, &at);
    }
    if (!pictures || e.type != EType::Dimension || (!e.block.empty() && t.block(e.block))) return write(to, e, "", &to == &after ? around(e) : "", own, codes);
    const std::string name = "*Dnew" + std::to_string(++drawn);
    Row(o, "B") << name << 0.0 << 0.0 << "";
    for (auto& q : drawDimension(e, t)) {
      if (TextStyleDef f; ownFont(q.style, f)) {
        q.style = t.dimStyleDef(e.style).textStyle;
        const bool bold = dimValue(e, t, "Bold") == "Yes", italic = dimValue(e, t, "Italic") == "Yes";
        q.text = "{\\f" + dimValue(e, t, "Font") + "|b" + (bold ? "1" : "0") + "|i" + (italic ? "1" : "0") + "|c0|p34;" + q.text + "}";
      }
      write(o, q);
    }
    o += "/B\n";
    write(to, e, name, "", own, codes);
  };
  for (auto& [k, b] : t.blocks) {
    if (fromXref(b->name)) continue;                      // read again from the other drawing
    std::string own;
    if (b->path.empty()) for (auto& e : b->entities) each(own, e);
    { Row r(o, "B"); r << b->name << b->base.x << b->base.y << b->description; if (!b->path.empty()) r << b->path << b->overlay << b->unloaded; }
    o += own + "/B\n";
  }
  for (Id i : db.orderOf("")) each(after, *db.get(i));
  for (auto& l : t.layouts) for (Id i : db.orderOf(l.name)) each(after, *db.get(i));
  if (pictures) {
    std::set<std::string> seen;
    auto note = [&](const Entity& e) {
      if (e.type != EType::Image || !seen.insert(e.text).second) return;
      if (auto s = bitmapSize(findFile(e.text, folder))) Row(o, "I") << e.text << s->first << s->second;
    };
    for (auto& [k, b] : t.blocks) if (b->path.empty()) for (auto& e : b->entities) note(e);
    for (Id i : db.orderOf("")) note(*db.get(i));
    for (auto& l : t.layouts) for (Id i : db.orderOf(l.name)) note(*db.get(i));
  }
  return o + after;
}

bool readDrawing(const std::string& text, MemDb& db, std::string& why) {
  if (text.rfind("AKRITI-DRAWING\t1", 0) != 0) { why = "This is not an " AK_APP_NAME " drawing."; return false; }
  MemDb out;
  Tables t;
  t.layers.clear();
  t.linetypes.clear();
  t.textStyles.clear();
  t.dimStyles.clear();
  std::vector<std::pair<std::string, std::string>> looks;  // of each dimension style: numbers of a DWG, and other settings by name
  std::vector<Entity> all;
  std::vector<int> nth;                                    // where each object of the list went, -1 = refused
  std::vector<std::pair<std::size_t, std::string>> follow;
  std::vector<std::pair<Constraint, std::string>> rules;   // with the objects they name, still to be found
  std::shared_ptr<BlockDef> block;
  Entity* last = nullptr;
  int bad = 0;
  std::string_view s(text);
  for (std::size_t a = 0; a < s.size();) {
    std::size_t e = s.find('\n', a);
    if (e == std::string_view::npos) e = s.size();
    auto line = s.substr(a, e - a);
    a = e + 1;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty()) continue;
    auto f = split(line, '\t');
    auto S = [&](std::size_t i) { return i < f.size() ? unesc(f[i]) : std::string(); };
    auto N = [&](std::size_t i) { return i < f.size() ? num(f[i]) : 0.0; };
    auto I = [&](std::size_t i) { return i < f.size() ? whole(f[i]) : 0; };
    auto C = [&](std::size_t i) -> std::optional<std::uint32_t> { if (i >= f.size() || f[i] == "-" || f[i].empty()) return {}; return std::uint32_t(num(f[i])) & 0xFFFFFF; };
    if (f[0] == "E") {
      auto q = read(f);
      last = nullptr;
      if (!block) nth.push_back(q ? int(all.size()) : -1);
      if (!q) { ++bad; continue; }
      if (!block) for (auto& w : f) if (w.rfind("so=", 0) == 0) follow.push_back({all.size(), std::string(w.substr(3))});
      auto& to = block ? block->entities : all;
      to.push_back(std::move(*q));
      last = &to.back();
    } else if (f[0] == "A") {
      if (last && f.size() > 6) last->attribs.push_back({S(1), S(2), {N(3), N(4)}, std::max(0.0, N(5)), N(6), S(7)});
    } else if (f[0] == "Q") {
      if (!S(1).empty()) t.parameters.push_back({S(1), S(2), N(3)});
    } else if (f[0] == "K") {
      Constraint c;
      c.kind = S(1); c.name = S(2); c.worth = S(3); c.value = N(4); c.where = {N(5), N(6)};
      if (f.size() > 8) c.extra = numbers(f[8]);
      rules.push_back({c, S(7)});
    } else if (f[0] == "B") {
      block = std::make_shared<BlockDef>();
      block->name = S(1);
      block->base = {N(2), N(3)};
      block->description = S(4);
      block->path = S(5);
      block->overlay = I(6);
      block->unloaded = I(7);
    } else if (f[0] == "/B") {
      if (block && !block->name.empty()) t.blocks[block->name] = block;
      block.reset();
      last = nullptr;
    } else if (f[0] == "L") {
      LayerDef l;
      l.name = S(1); l.color = std::clamp(I(2), 1, 255); l.trueColor = C(3); l.linetype = S(4); l.lineweight = I(5);
      l.on = I(6); l.frozen = I(7); l.locked = I(8); l.plot = I(9); l.transparency = std::clamp(I(10), 0, 90); l.description = S(11);
      if (!l.name.empty() && !t.layer(l.name)) t.layers.push_back(l);
    } else if (f[0] == "T") {
      LinetypeDef l;
      l.name = S(1); l.description = S(3);
      if (f.size() > 2) l.dashes = numbers(f[2]);
      if (!l.name.empty() && !t.linetype(l.name)) t.linetypes.push_back(l);
    } else if (f[0] == "S") {
      TextStyleDef k;
      k.name = S(1); k.font = S(2); k.height = N(3); k.widthFactor = N(4) > 0 ? N(4) : 1; k.oblique = std::clamp(N(5), -1.48, 1.48);
      if (!k.name.empty() && !t.textStyleDef(k.name)) t.textStyles.push_back(k);
    } else if (f[0] == "D") {
      DimStyleDef k;
      k.name = S(1); k.textStyle = S(2); k.scale = N(3) > 0 ? N(3) : 1; k.arrow = N(4); k.text = N(5) > 0 ? N(5) : 2.5; k.gap = N(6); k.extOffset = N(7); k.extBeyond = N(8); k.lfac = N(9) != 0 ? N(9) : 1; k.baseline = N(10);
      k.units = std::clamp(I(11), 1, 6); k.precision = std::clamp(I(12), 0, 8); k.prefix = S(13); k.suffix = S(14); k.arrowType = arrowName(S(15)); k.textAbove = I(16); k.textAligned = I(17); k.zeroTrail = I(18);
      if (k.name.empty()) continue;
      k.came = S(21).empty() ? S(19) : S(21);
      t.dimStyles.push_back(k);
      looks.push_back({S(19), S(20)});
    } else if (f[0] == "P") {
      LayoutDef k;
      k.name = S(1); k.width = N(2) > 1 ? N(2) : 420; k.height = N(3) > 1 ? N(3) : 297; k.margin = N(4); k.paper = S(5); if (f.size() > 6 && !S(6).empty()) k.plotStyle = S(6);
      if (N(7) > 1e-6) k.unit = N(7);
      k.ox = N(8);
      k.oy = N(9);
      if (!k.name.empty()) t.layouts.push_back(k);
    } else if (f[0] == "G") {
      t.limLo = {N(1), N(2)};
      t.limHi = {N(3), N(4)};
      if (!S(5).empty()) t.mlineStyle = S(5);
      t.leaderStyle = S(6);
    } else if (f[0] == "C") t.ucs = {S(1), {N(2), N(3)}, N(4)};
    else if (f[0] == "N") { if (!S(1).empty()) t.ucss.push_back({S(1), {N(2), N(3)}, N(4)}); }
    else if (f[0] == "V") { if (!S(1).empty()) t.views.push_back({S(1), S(2), {N(3), N(4)}, std::max(N(5), 1e-9), std::max(N(6), 1e-9), N(7)}); }
    else if (f[0] == "M") {
      MlineStyleDef m;
      m.name = S(1);
      m.description = S(2);
      m.lines.clear();
      if (f.size() > 3 && !f[3].empty()) for (auto q : split(f[3], ';')) {
        auto n = split(q, ',');
        if (n.size() > 2) m.lines.push_back({num(n[0]), std::clamp(whole(n[1]), 0, 256), unesc(n[2])});
      }
      m.caps = I(4);
      if (m.name.empty() || m.lines.empty()) continue;
      std::erase_if(t.mlineStyles, [&](auto& q) { return sameName(q.name, m.name); });
      t.mlineStyles.push_back(m);
    } else if (f[0] == "Y") {
      LayerDef l;
      l.name = S(2); l.color = std::clamp(I(3), 1, 255); l.trueColor = C(4); l.linetype = S(5); l.lineweight = I(6); l.on = I(7); l.frozen = I(8); l.locked = I(9); l.plot = I(10); l.transparency = std::clamp(I(11), 0, 90);
      if (!S(1).empty() && !l.name.empty()) t.layerStates[S(1)].push_back(l);
    } else if (f[0] == "U") {
      t.lunits = std::clamp(I(1), 1, 6); t.luprec = std::clamp(I(2), 0, 8); t.aunits = std::clamp(I(3), 0, 4); t.auprec = std::clamp(I(4), 0, 8); t.insunits = S(5); t.ltscale = N(6) > 0 ? N(6) : 1; t.textHeight = N(7) > 0 ? N(7) : 2.5;
      t.pointMode = I(8); t.pointSize = N(9); t.current.layer = S(10); t.textStyle = S(11); t.dimStyle = S(12); t.current.color = f.size() > 13 ? std::clamp(I(13), 0, 256) : int(kByLayer); t.current.trueColor = C(14);
      if (f.size() > 15) t.current.linetype = S(15);
      if (f.size() > 16) t.current.lineweight = I(16);
      if (f.size() > 17 && N(17) > 0) t.current.ltscale = N(17);
      if (f.size() > 18) t.metric = I(18);
      if (f.size() > 19) t.tableObjects = I(19);
    }
  }
  if (!t.layer("0")) t.layers.insert(t.layers.begin(), LayerDef{});
  for (auto& l : standardLinetypes(true)) if (!t.linetype(l.name)) t.linetypes.push_back(l);
  if (t.textStyles.empty()) t.textStyles.push_back({});
  if (t.dimStyles.empty()) t.dimStyles.push_back({});
  // Now that the units and text styles are known.
  for (std::size_t i = 0; i < looks.size(); ++i) {
    DimStyleDef k = t.dimStyles[i];
    if (!looks[i].first.empty()) applyCodes(t, k, readCodes(looks[i].first));
    const Settings words = readSettings(looks[i].second);
    if (looks[i].first.empty()) k.more = words;            // exactly as it was
    else {
      if (auto u = words.find("LengthUnits"); u != words.end()) k.more["LengthUnits"] = u->second;   // the factor counts it in already
      for (auto& [n, v] : words) if (n != "MeasureScale" && n != "LengthUnits") try { setDimSetting(t, k, n, v); } catch (const std::exception&) {}
      if (auto u = words.find("ShowUnits"); u != words.end() && u->second == "Yes")   // it stands in the suffix for other programs
        for (const char* w : {" mm", " cm", " m", "\"", "'"}) if (k.suffix.rfind(w, 0) == 0) { k.suffix.erase(0, std::string(w).size()); break; }
    }
    t.dimStyles[i] = k;
  }
  auto dress = [&](Entity& e) { if (auto c = e.own.find("codes"); c != e.own.end()) { const auto n = readCodes(c->second); e.own.erase(c); Entity q = e; q.own.clear(); ownFromCodes(q, t, n); for (auto& [k, v] : e.own) q.own[k] = v; e.own = q.own; } };
  for (auto& e : all) dress(e);
  for (auto& [n, b] : t.blocks)
    if (std::any_of(b->entities.begin(), b->entities.end(), [](auto& e) { return e.own.count("codes") != 0; })) {
      auto q = std::make_shared<BlockDef>(*b);
      for (auto& e : q->entities) dress(e);
      b = q;
    }
  if (!t.layer(t.current.layer)) t.current.layer = "0";
  if (!t.textStyleDef(t.textStyle)) t.textStyle = t.textStyles[0].name;
  bool have = false;
  for (auto& k : t.dimStyles) have |= sameName(k.name, t.dimStyle);
  if (!have) t.dimStyle = t.dimStyles[0].name;
  // Layers that objects name but the file forgot.
  auto need = [&](const Entity& e) { if (!t.layer(e.props.layer)) { LayerDef l; l.name = e.props.layer; t.layers.push_back(l); } };
  for (auto& e : all) need(e);
  for (auto& [n, b] : t.blocks) for (auto& e : b->entities) need(e);
  out.setTables(std::move(t));
  std::vector<Id> ids(all.size(), 0);
  std::unordered_map<std::string, Id> named;
  for (std::size_t at = 0; at < all.size(); ++at) {
    auto& e = all[at];
    if (!e.space.empty()) { bool known = false; for (auto& l : out.tables().layouts) known |= l.name == e.space; if (!known) continue; }
    out.space = e.space;
    const std::string handle = e.handle;
    ids[at] = out.add(std::move(e));
    if (!handle.empty()) named[handle] = ids[at];
  }
  auto objectOf = [&](std::string_view w) -> Id {          // by handle, or by its place in the list
    if (!w.empty() && w[0] == '#') { auto k = named.find(std::string(w.substr(1))); return k == named.end() ? 0 : k->second; }
    const int n = whole(w);
    return n >= 0 && std::size_t(n) < nth.size() && nth[std::size_t(n)] >= 0 ? ids[std::size_t(nth[std::size_t(n)])] : 0;
  };
  if (!rules.empty()) {
    Tables q = out.tables();
    for (auto& [c, list] : rules) {
      for (auto w : split(list, ';')) if (auto d = w.rfind(':'); d != std::string_view::npos) c.at.push_back({objectOf(w.substr(0, d)), whole(w.substr(d + 1))});
      const auto look = [&](Id i) { return out.get(i); };
      if (!c.at.empty() && std::all_of(c.at.begin(), c.at.end(), [&](auto& r) { return out.get(r.id); }) && !offBy(c, look).empty()) q.constraints.push_back(c);
    }
    if (std::string bad2; !workOutSizes(q, bad2)) q.constraints.clear();
    out.setTables(std::move(q));
  }
  for (auto& [at, list] : follow) if (ids[at]) {
    std::vector<Id> so;
    if (list != "-") for (auto w : split(list, ',')) {
      Id i = objectOf(w);
      if (!i || i == ids[at]) { so = {0}; break; }
      so.push_back(i);
    }
    Entity e = *out.get(ids[at]);
    e.sources = so;
    out.set(ids[at], std::move(e));
  }
  out.space.clear();
  db = std::move(out);
  why = bad ? std::to_string(bad) + " object(s) could not be read." : "";
  return true;
}

ModelPlot modelPlot(const MemDb& db, const PlotJob& j) {
  Box2 paper{{j.margin, j.margin}, {j.width - j.margin, j.height - j.margin}};
  Box2 win = j.window;
  if (!win.valid()) for (Id i : db.orderOf("")) if (auto t = db.get(i)->type; t != EType::XLine && t != EType::Ray && db.visible(i)) win.add(db.box(i));
  if (!win.valid()) return {};
  double w = std::max(win.hi.x - win.lo.x, 1e-9), h = std::max(win.hi.y - win.lo.y, 1e-9);
  double mm = j.scale > 0 ? j.scale : std::min((paper.hi.x - paper.lo.x) / w, (paper.hi.y - paper.lo.y) / h);
  P2 to = j.centre ? paper.center() : paper.lo + P2{j.offX, j.offY} + P2{w, h} * (mm / 2);
  return {{win.center() - P2{w, h} / 2, win.center() + P2{w, h} / 2}, mm, to};
}

// ---- PDF ------------------------------------------------------------------------------------------------------------
namespace {
using Page = PdfBook::Page;
using Files = std::map<std::string, int>;                 // picture file to its number, 0 = cannot be read

Page drawPage(const MemDb& db, const PlotJob& j, Files& files) {
  constexpr double kPt = 72 / 25.4;
  Page pg{"", j.width * kPt, j.height * kPt, ""};
  std::string& o = pg.ops;
  auto n = [&](double v) { char b[32]; int k = std::snprintf(b, sizeof b, "%.2f", v); while (k > 1 && b[k - 1] == '0') --k; if (b[k - 1] == '.') --k; o.append(b, std::size_t(k)); o += ' '; };
  // `mm` paper millimetres per unit, `from` the drawing point at paper point `to`.
  auto part = [&](const std::string& space, P2 from, P2 to, double mm, const Box2& clip, double unit, const std::vector<std::string>& frozen, double turn = 0, const std::vector<P2>& outline = {}) {
    o += "q ";
    if (!outline.empty()) {
      for (std::size_t i = 0; i < outline.size(); ++i) { n(outline[i].x * kPt); n(outline[i].y * kPt); o += i ? "l " : "m "; }
      o += "h W n\n";
    }
    n(clip.lo.x * kPt); n(clip.lo.y * kPt); n((clip.hi.x - clip.lo.x) * kPt); n((clip.hi.y - clip.lo.y) * kPt);
    o += "re W n 1 J 1 j\n";
    const Xform R = Xform::rotate({}, turn), back = Xform::rotate({}, -turn);
    DisplayOptions d;
    d.background = 0xFFFFFF;
    d.pixel = 0.05 / mm;                                  // twentieths of a millimetre
    d.pixelsPerMm = 20;
    d.lineweights = j.lineweights;
    d.plotting = true;
    d.mono = j.colours == "Monochrome";
    d.grey = j.colours == "Grey";
    d.origin = from;
    d.ltscale = space.empty() && !j.space.empty() ? unit / mm : 1;
    d.frozen = frozen;
    Box2 seen;
    for (P2 q : {clip.lo, P2{clip.hi.x, clip.lo.y}, clip.hi, P2{clip.lo.x, clip.hi.y}}) seen.add(from + back((q - to) / mm));
    d.clip = seen;
    std::uint32_t col = 1;
    int through = 255;
    double width = -1;
    std::vector<Piece> ps;
    P2 pen{1e300, 0};
    bool open = false;
    int fills = 0;                                          // pieces of areas gathered into one path, so no seams show between them
    auto close = [&] { if (open) o += "S\n", open = false; if (fills) o += "f\n", fills = 0; };
    const double k = mm * kPt;
    const P2 at = to * kPt;
    auto on = [&](double x, double y) { return at + R(P2{x, y}) * k; };
    auto picture = [&](const Picture& p) {
      const std::string file = findFile(p.file, j.folder);
      if (file.empty()) return;
      const int number = files.try_emplace(file, int(files.size()) + 1).first->second;
      close();
      o += "q\n";
      for (auto& q : p.at) { for (int c = 0; c < 4; ++c) { P2 v = on(q[std::size_t(c)].x, q[std::size_t(c)].y); n(v.x); n(v.y); o += c ? "l " : "m "; } o += "h\n"; }
      o += "W n\n";
      P2 u = R(p.across) * k, w = R(p.up) * k, c = on(p.corner.x, p.corner.y);
      n(u.x); n(u.y); n(w.x); n(w.y); n(c.x); n(c.y);
      o += "cm /Im" + std::to_string(number) + " Do Q\n";
    };
    std::vector<Picture> pics;
    for (Id i : db.orderOf(space)) {
      const Entity& e = *db.get(i);
      auto* l = db.tables().layer(e.props.layer);
      if ((l && (!l->on || l->frozen || !l->plot)) || db.hidden.count(i) || !db.box(i).overlaps(seen)) continue;
      ps.clear();
      pics.clear();
      display(e, db.tables(), d, ps, &pics);
      std::size_t nth = 0, seenPics = 0;
      for (auto& p : ps) {
        while (seenPics < pics.size() && pics[seenPics].after <= nth) picture(pics[seenPics++]);
        ++nth;
        if (const int a = int(p.rgba >> 24); a != through && a > 0) {
          close();
          through = a;
          if (a < 255) pg.through.insert(a);
          o += "/A" + std::to_string(a) + " gs\n";
        }
        if ((p.rgba & 0xFFFFFF) != col) {
          close();
          col = p.rgba & 0xFFFFFF;
          for (const char* op : {"RG ", "rg\n"}) { n((col & 255) / 255.0); n((col >> 8 & 255) / 255.0); n((col >> 16 & 255) / 255.0); o += op; }
        }
        if (p.width > 0) {
          double w = j.lineweights ? std::max(0.05, double(p.width) / 20) : 0.13;
          if (fills) close();
          if (w != width) { close(); width = w; n(w * kPt); o += "w\n"; }
          P2 a = on(p.x0, p.y0), b = on(p.x1, p.y1);
          if (!open || dist(a, pen) > 1e-3) { n(a.x); n(a.y); o += "m "; }
          n(b.x); n(b.y);
          o += "l\n";
          pen = b;
          open = true;
        } else {
          if (open || fills > 2000) close();
          P2 q[] = {on(p.x0, p.y0), on(p.x1, p.y1), on(p.x2, p.y2), on(p.x3, p.y3)};
          if ((q[2] - q[0]).cross(q[3] - q[1]) < 0) std::swap(q[1], q[3]);   // all one way round, or pieces that overlap would cancel out
          for (int c = 0; c < 4; ++c) { n(q[c].x); n(q[c].y); o += c ? "l " : "m "; }
          o += "h\n";
          ++fills;
        }
      }
      while (seenPics < pics.size()) picture(pics[seenPics++]);
    }
    close();
    o += "Q\n";
  };
  if (!j.space.empty()) {
    for (Id i : db.orderOf(j.space)) {
      const Entity& e = *db.get(i);
      if (e.type != EType::Viewport || e.v.size() < 2 || !(e.patternScale > 0) || !db.visible(i)) continue;
      P2 h = P2{e.sx / 2, e.sy / 2} * j.unit, c = (e.p() - P2{j.ox, j.oy}) * j.unit;
      std::vector<P2> edge;
      if (!e.loops.empty()) for (P2 q : viewportOutline(e)) edge.push_back((q - P2{j.ox, j.oy}) * j.unit);
      part("", e.p(1), c, e.patternScale * j.unit, {c - h, c + h}, j.unit, frozenIn(e), e.rotation, edge);
    }
    part(j.space, {j.ox, j.oy}, {0, 0}, j.unit, {{0, 0}, {j.width, j.height}}, j.unit, {});
    return pg;
  }
  auto [win, mm, to] = modelPlot(db, j);
  if (!win.valid()) return pg;
  const double w = win.hi.x - win.lo.x, h = win.hi.y - win.lo.y;
  Box2 clip{to - P2{w, h} * (mm / 2), to + P2{w, h} * (mm / 2)};
  clip.lo = {std::max(clip.lo.x, 0.0), std::max(clip.lo.y, 0.0)};
  clip.hi = {std::min(clip.hi.x, j.width), std::min(clip.hi.y, j.height)};
  if (clip.valid()) part("", win.center(), to, mm, clip, 1, {});
  return pg;
}
}  // namespace

static std::string utf16Hex(const std::string& s) {        // how a PDF writes letters of any language
  std::string o = "FEFF";
  auto put = [&](unsigned c) { char b[8]; std::snprintf(b, sizeof b, "%04X", c & 0xFFFF); o += b; };
  for (std::size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const int more = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    unsigned v = more == 0 ? c : c & (0x3Fu >> more);
    for (int k = 1; k <= more && i + std::size_t(k) < s.size(); ++k) v = v << 6 | (static_cast<unsigned char>(s[i + std::size_t(k)]) & 0x3Fu);
    if (v > 0xFFFF) put(0xD800 + ((v - 0x10000) >> 10)), put(0xDC00 + ((v - 0x10000) & 0x3FF)); else put(v);
    i += std::size_t(more) + 1;
  }
  return o;
}
std::string plotPdf(const MemDb& db, const PlotJob& j) { return plotPdf(db, std::vector<PlotJob>{j}); }
std::string plotPdf(const MemDb& db, const std::vector<PlotJob>& jobs) {
  PdfBook k;
  for (auto& j : jobs) k.add(db, j);
  return k.finish();
}
void PdfBook::add(const MemDb& db, const PlotJob& j, const std::string& title) {
  Page p = drawPage(db, j, files_);
  int len = 0;                                             // packed right away: a set can have hundreds of pages
  unsigned char* z = p.ops.size() < 1500000000 ? stbi_zlib_compress(reinterpret_cast<unsigned char*>(p.ops.data()), int(p.ops.size()), &len, 6) : nullptr;
  std::string body = z ? std::string(reinterpret_cast<char*>(z), std::size_t(len)) : p.ops;
  if (z) STBIW_FREE(z);
  p.ops = "<< /Length " + std::to_string(body.size()) + (z ? " /Filter /FlateDecode" : "") + " >>\nstream\n" + body + "\nendstream";
  p.title = title;
  pages_.push_back(std::move(p));
  grey_ |= j.colours != "Colour";
}
std::string PdfBook::finish() {
  std::string o = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
  std::vector<std::size_t> at;
  auto obj = [&](const std::string& body) { at.push_back(o.size()); o += std::to_string(at.size()) + " 0 obj\n" + body + "\nendobj\n"; };
  auto& files = files_;
  auto& pages = pages_;
  // Pictures come after the pages, each with its see-through part after it.
  const std::size_t first = 3 + pages.size() * 2;
  std::string uses;
  for (auto& [file, n] : files) uses += "/Im" + std::to_string(n) + " " + std::to_string(first + std::size_t(n - 1) * 2) + " 0 R ";
  auto packed = [&](const std::vector<std::uint8_t>& raw, const std::string& head) {
    int len = 0;
    unsigned char* z = stbi_zlib_compress(const_cast<unsigned char*>(raw.data()), int(raw.size()), &len, 6);
    std::string body(reinterpret_cast<char*>(z), std::size_t(len));
    STBIW_FREE(z);
    return "<< /Type /XObject /Subtype /Image " + head + " /BitsPerComponent 8 /Filter /FlateDecode /Length " + std::to_string(body.size()) + " >>\nstream\n" + body + "\nendstream";
  };
  std::string kids;
  for (std::size_t i = 0; i < pages.size(); ++i) kids += std::to_string(3 + i * 2) + " 0 R ";
  // The list of pages stands after the pictures.
  std::vector<std::size_t> named;
  for (std::size_t i = 0; i < pages.size(); ++i) if (!pages[i].title.empty()) named.push_back(i);
  const std::size_t marks = first + files.size() * 2;
  obj("<< /Type /Catalog /Pages 2 0 R" + (named.empty() ? std::string() : " /PageMode /UseOutlines /Outlines " + std::to_string(marks) + " 0 R") + " >>");
  obj("<< /Type /Pages /Count " + std::to_string(pages.size()) + " /Kids [ " + kids + "] >>");
  for (std::size_t i = 0; i < pages.size(); ++i) {
    Page& p = pages[i];
    std::string states;
    if (!p.through.empty()) {
      states = " /ExtGState << /A255 << /ca 1 /CA 1 >> ";
      for (int a : p.through) { char b[80]; std::snprintf(b, sizeof b, "/A%d << /ca %.3f /CA %.3f >> ", a, a / 255.0, a / 255.0); states += b; }
      states += ">>";
    }
    char box[80];
    std::snprintf(box, sizeof box, "%.2f %.2f", p.w, p.h);
    obj("<< /Type /Page /Parent 2 0 R /Resources << /XObject << " + uses + ">>" + states + " >> /MediaBox [0 0 " + std::string(box) + "] /Contents " + std::to_string(4 + i * 2) + " 0 R >>");
    obj(p.ops);
  }
  std::vector<std::string> byNumber(files.size());
  for (auto& [file, n] : files) byNumber[std::size_t(n - 1)] = file;
  for (std::size_t i = 0; i < byNumber.size(); ++i) {
    auto b = loadBitmap(byNumber[i]);
    if (!b) { b.emplace(); b->w = b->h = 1; b->rgba = {255, 255, 255, 0}; b->clear = true; }
    const bool grey = grey_;
    std::vector<std::uint8_t> rgb, a;
    for (std::size_t k = 0; k + 3 < b->rgba.size(); k += 4) {
      auto* q = &b->rgba[k];
      if (grey) { auto g = std::uint8_t(0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2]); rgb.insert(rgb.end(), {g, g, g}); }
      else rgb.insert(rgb.end(), {q[0], q[1], q[2]});
      a.push_back(q[3]);
    }
    const std::string size = "/Width " + std::to_string(b->w) + " /Height " + std::to_string(b->h);
    obj(packed(rgb, size + " /ColorSpace /DeviceRGB" + (b->clear ? " /SMask " + std::to_string(first + i * 2 + 1) + " 0 R" : "")));
    if (b->clear) obj(packed(a, size + " /ColorSpace /DeviceGray")); else obj("null");
  }
  if (!named.empty()) {
    auto ref = [&](std::size_t n) { return std::to_string(marks + n) + " 0 R"; };
    obj("<< /Type /Outlines /First " + ref(1) + " /Last " + ref(named.size()) + " /Count " + std::to_string(named.size()) + " >>");
    for (std::size_t i = 0; i < named.size(); ++i)
      obj("<< /Title <" + utf16Hex(pages[named[i]].title) + "> /Parent " + ref(0) + (i ? " /Prev " + ref(i) : "") + (i + 1 < named.size() ? " /Next " + ref(i + 2) : "") + " /Dest [" + std::to_string(3 + named[i] * 2) + " 0 R /Fit] >>");
  }
  std::size_t x = o.size();
  o += "xref\n0 " + std::to_string(at.size() + 1) + "\n0000000000 65535 f \n";
  for (auto a : at) { char b[24]; std::snprintf(b, sizeof b, "%010zu 00000 n \n", a); o += b; }
  o += "trailer\n<< /Size " + std::to_string(at.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(x) + "\n%%EOF\n";
  return o;
}

}  // namespace ak::draft
