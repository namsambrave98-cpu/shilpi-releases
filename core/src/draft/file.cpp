#include <akriti/draft/file.hpp>
#include <akriti/draft/geom2d.hpp>

#include <akriti/draft/constrain.hpp>
#include <akriti/draft/dims.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/draft/display.hpp>
#include <akriti/layouts.hpp>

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
  // A block open for editing goes into the file as it is now, so that a copy saved half way is whole.
  Tables shut;
  if (auto b = openBlock(db)) shut = db.tables(), shut.blocks[b->name] = std::make_shared<const BlockDef>(*b);
  const bool open = bool(shut.open);
  const Tables& t = open ? shut : db.tables();
  auto loose = [&](Id i) { return open && db.get(i)->group == kOpenBlock; };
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
  for (Id i : db.orderOf("")) if (!loose(i)) place.emplace(i, place.size());
  for (auto& l : t.layouts) for (Id i : db.orderOf(l.name)) if (!loose(i)) place.emplace(i, place.size());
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
    const std::string codes = pictures && e.type != EType::Hatch ? writeCodes(ownCodes(e, t)) : "", own = writeSettings(pictures ? dwgCannot(e.own) : e.own.get());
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
  for (Id i : db.orderOf("")) if (!loose(i)) each(after, *db.get(i));
  for (auto& l : t.layouts) for (Id i : db.orderOf(l.name)) if (!loose(i)) each(after, *db.get(i));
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

// ---- pages ----------------------------------------------------------------------------------------------------------
layouts::Page plotPage(const MemDb& db, const PlotJob& j, std::map<std::string, LayerId>* layers,
                       std::map<std::string, std::shared_ptr<const layouts::Item>>* pictures) {
  using layouts::Item;
  layouts::Page pg;
  pg.width = j.width, pg.height = j.height;
  pg.name = j.space.empty() ? "Model" : j.space;
  std::map<std::string, LayerId> ownLayers;
  std::map<std::string, std::shared_ptr<const Item>> ownPictures;
  auto& names = layers ? *layers : ownLayers;
  auto& loaded = pictures ? *pictures : ownPictures;
  const auto table = plotstyles::find(j.plotStyles);

  // A picture file as the pixels and see-through bytes every writer takes.
  auto pictureOf = [&](const std::string& file) {
    const std::string key = file + (j.colours == "Colour" ? "" : "|grey");
    auto& p = loaded[key];
    if (!p) {
      auto b = loadBitmap(file);
      auto item = std::make_shared<Item>();
      item->kind = Item::Image;
      if (b && b->w > 0 && b->h > 0) {
        auto rgb = std::make_shared<std::vector<std::uint8_t>>();
        auto mask = std::make_shared<std::vector<std::uint8_t>>();
        for (std::size_t k = 0; k + 3 < b->rgba.size(); k += 4) {
          auto* q = &b->rgba[k];
          if (j.colours != "Colour") {
            const auto g = std::uint8_t(0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2]);
            rgb->insert(rgb->end(), {g, g, g});
          } else rgb->insert(rgb->end(), {q[0], q[1], q[2]});
          mask->push_back(q[3]);
        }
        item->rgb = rgb, item->pxW = b->w, item->pxH = b->h;
        if (b->clear) item->mask = mask;
      }
      p = item;
    }
    return p;
  };

  // `mm` paper millimetres per unit, `from` the drawing point at paper point `to`.
  auto part = [&](const std::string& space, P2 from, P2 to, double mm, const Box2& clip, double unit, const std::vector<std::string>& frozen, double turn = 0, const std::vector<P2>& outline = {}) {
    layouts::Group group;
    group.clip = layouts::Rect{clip.lo.x, clip.lo.y, clip.hi.x, clip.hi.y};
    for (auto& q : outline) group.outline.push_back({q.x, q.y});
    const Xform R = Xform::rotate({}, turn), back = Xform::rotate({}, -turn);
    DisplayOptions d;
    d.background = 0xFFFFFF;
    d.pixel = 0.05 / mm;                                  // twentieths of a millimetre
    d.pixelsPerMm = 20;
    d.lineweights = j.lineweights;
    d.plotting = true;
    d.styles = table.get();
    d.mono = !table && j.colours == "Monochrome";
    d.grey = !table && j.colours == "Grey";
    d.origin = from;
    d.ltscale = space.empty() && !j.space.empty() ? unit / mm : 1;
    d.frozen = frozen;
    Box2 seen;
    for (P2 q : {clip.lo, P2{clip.hi.x, clip.lo.y}, clip.hi, P2{clip.lo.x, clip.hi.y}}) seen.add(from + back((q - to) / mm));
    d.clip = seen;
    auto on = [&](double x, double y) { P2 q = to + R(P2{x, y}) * mm; return layouts::P2{q.x, q.y}; };
    auto dir = [&](P2 v) { P2 q = R(v) * mm; return layouts::P2{q.x, q.y}; };

    Item line, area;                                      // being filled: lines of one pen, areas of one colour
    line.kind = Item::Stroke, area.kind = Item::Fill, area.nonzero = true;
    auto flushLine = [&] { if (!line.paths.empty()) group.items.push_back(line), line.paths.clear(); };
    auto flushArea = [&] { if (!area.paths.empty()) group.items.push_back(area), area.paths.clear(); };
    auto picture = [&](const Picture& p, LayerId layer) {
      const std::string file = findFile(p.file, j.folder);
      if (file.empty()) return;
      auto src = pictureOf(file);
      if (!src->rgb) return;
      flushLine(), flushArea();
      Item im = *src;
      im.layer = layer;
      im.at = on(p.corner.x, p.corner.y), im.across = dir(p.across), im.up = dir(p.up);
      for (auto& q : p.at) {
        std::vector<layouts::P2> loop;
        for (int c = 0; c < 4; ++c) loop.push_back(on(q[std::size_t(c)].x, q[std::size_t(c)].y));
        im.paths.push_back(std::move(loop));
      }
      group.items.push_back(std::move(im));
    };

    std::uint8_t alpha = 255;
    std::vector<Piece> ps;
    std::vector<Picture> pics;
    for (Id i : db.orderOf(space)) {
      const Entity& e = *db.get(i);
      auto* l = db.tables().layer(e.props.layer);
      if ((l && (!l->on || l->frozen || !l->plot)) || db.away(i) || !db.box(i).overlaps(seen)) continue;
      ps.clear();
      pics.clear();
      display(e, db.tables(), d, ps, &pics);
      LayerId layer = kNoLayer;
      if (l) {
        auto [it, added] = names.try_emplace(l->name, LayerId(names.size() + 1));
        layer = it->second;
      }
      if (layer != line.layer) flushLine(), line.layer = layer;
      if (layer != area.layer) flushArea(), area.layer = layer;
      std::size_t nth = 0, seenPics = 0;
      for (auto& p : ps) {
        while (seenPics < pics.size() && pics[seenPics].after <= nth) picture(pics[seenPics++], layer);
        ++nth;
        if (const int a = int(p.rgba >> 24); a > 0) alpha = std::uint8_t(a);
        const Color c{std::uint8_t(p.rgba & 255), std::uint8_t(p.rgba >> 8 & 255), std::uint8_t(p.rgba >> 16 & 255)};
        if (p.width > 0) {
          const double w = j.lineweights ? std::max(0.05, double(p.width) / 20) : 0.13;
          flushArea();
          if (!(line.pen.color == c) || line.pen.width != w || line.alpha != alpha) flushLine(), line.pen = {w, c}, line.alpha = alpha;
          const layouts::P2 a = on(p.x0, p.y0), b = on(p.x1, p.y1);
          if (line.paths.empty() || std::hypot(line.paths.back().back()[0] - a[0], line.paths.back().back()[1] - a[1]) > 1e-3) line.paths.push_back({a});
          line.paths.back().push_back(b);
        } else {
          flushLine();
          if (!(area.pen.color == c) || area.alpha != alpha || area.paths.size() > 2000) flushArea(), area.pen.color = c, area.alpha = alpha;
          P2 q[] = {to + R(P2{p.x0, p.y0}) * mm, to + R(P2{p.x1, p.y1}) * mm, to + R(P2{p.x2, p.y2}) * mm, to + R(P2{p.x3, p.y3}) * mm};
          if ((q[2] - q[0]).cross(q[3] - q[1]) < 0) std::swap(q[1], q[3]);   // all one way round, or pieces that overlap would cancel out
          area.paths.push_back({{q[0].x, q[0].y}, {q[1].x, q[1].y}, {q[2].x, q[2].y}, {q[3].x, q[3].y}});
        }
      }
      while (seenPics < pics.size()) picture(pics[seenPics++], layer);
    }
    flushLine(), flushArea();
    if (!group.items.empty()) pg.groups.push_back(std::move(group));
  };
  const double past = j.cutMarks ? std::max(j.bleed, 0.0) : 0;   // ink runs past the cut
  if (!j.space.empty()) {
    for (Id i : db.orderOf(j.space)) {
      const Entity& e = *db.get(i);
      if (e.type != EType::Viewport || e.v.size() < 2 || !(e.patternScale > 0) || !db.visible(i)) continue;
      P2 h = P2{e.sx / 2, e.sy / 2} * j.unit, c = (e.p() - P2{j.ox, j.oy}) * j.unit;
      std::vector<P2> edge;
      if (!e.loops.empty()) for (P2 q : viewportOutline(e)) edge.push_back((q - P2{j.ox, j.oy}) * j.unit);
      part("", e.p(1), c, e.patternScale * j.unit, {c - h, c + h}, j.unit, frozenIn(e), e.rotation, edge);
    }
    part(j.space, {j.ox, j.oy}, {0, 0}, j.unit, {{-past, -past}, {j.width + past, j.height + past}}, j.unit, {});
  } else if (auto [win, mm, to] = modelPlot(db, j); win.valid()) {
    const double w = win.hi.x - win.lo.x, h = win.hi.y - win.lo.y;
    Box2 clip{to - P2{w, h} * (mm / 2), to + P2{w, h} * (mm / 2)};
    clip.lo = {std::max(clip.lo.x, -past), std::max(clip.lo.y, -past)};
    clip.hi = {std::min(clip.hi.x, j.width + past), std::min(clip.hi.y, j.height + past)};
    if (clip.valid()) part("", win.center(), to, mm, clip, 1, {});
  }
  if (j.cutMarks) return layouts::withCutMarks(pg, j.bleed);
  return pg;
}

std::string plotPdf(const MemDb& db, const PlotJob& j) { return plotPdf(db, std::vector<PlotJob>{j}); }
std::string plotPdf(const MemDb& db, const std::vector<PlotJob>& jobs) {
  PdfBook k;
  for (auto& j : jobs) k.add(db, j);
  return k.finish();
}
PdfBook::PdfBook() = default;
PdfBook::~PdfBook() = default;
std::size_t PdfBook::pages() const { return pages_.size(); }

void PdfBook::add(const MemDb& db, const PlotJob& j, const std::string& title) {
  layouts::Page p = plotPage(db, j, &layers_, &pictures_);
  if (!title.empty()) p.name = title;
  pages_.push_back(std::move(p));
}
std::string PdfBook::finish() {
  std::map<LayerId, std::string> names;
  for (auto& [n, id] : layers_) names[id] = n;
  return layouts::pdf(pages_, layouts::PrintOptions{}, names);
}

}  // namespace ak::draft
