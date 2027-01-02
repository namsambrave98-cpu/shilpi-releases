#include <akriti/annotation.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/draft/text.hpp>
#include <akriti/drafting.hpp>
#include <akriti/units.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace ak::draft {

namespace {
// As it is shown, and exactly, for files.
std::string num(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.7g", std::fabs(v) < 1e-12 ? 0.0 : v);
  return b;
}
std::string fine(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.12g", v);
  return b;
}
double real(const std::string& s) { return std::strtod(s.c_str(), nullptr); }
const std::string& standard(const std::string& key) {
  static const std::string none;
  auto* f = annotation::styleField(key);
  return f ? f->standard : none;
}
const std::string& at(const Settings& s, const std::string& key) {
  auto i = s.find(key);
  return i == s.end() ? standard(key) : i->second;
}
bool feet(int units) { return units == 3 || units == 4; }
bool fractions(int units) { return units == 4 || units == 5; }
const char* formatOf(int units) { return units == 3 ? "FeetDecimalInches" : units == 4 ? "FeetInches" : units == 5 ? "Fractional" : "Decimal"; }
int unitsOf(const std::string& f) { return f == "FeetDecimalInches" ? 3 : f == "FeetInches" ? 4 : f == "Fractional" ? 5 : 2; }
double unitMm(const std::string& u, double model) { return u == "Centimetres" ? 10 : u == "Metres" ? 1000 : u == "Inches" ? 25.4 : u == "Feet" ? 304.8 : u == "Millimetres" ? 1 : model; }
std::string fraction(int precision) { return precision <= 0 ? "1" : "1/" + std::to_string(1 << std::min(precision, 6)); }
int precisionOf(const std::string& f) {
  const auto p = f.find('/');
  int den = p == std::string::npos ? 1 : std::atoi(f.c_str() + p + 1), n = 0;
  while (den > 1) den /= 2, ++n;
  return n;
}
const std::string* more(const DimStyleDef& d, const char* key) {
  auto i = d.more.find(key);
  return i == d.more.end() ? nullptr : &i->second;
}
// What a DWG multiplies lengths by, for a style that multiplies the length in its own unit by 1.
double ratio(const DimStyleDef& d, double mm, bool paper) {
  const std::string* u = more(d, "LengthUnits");
  return (paper ? 1 : mm) / (feet(d.units) ? 25.4 : unitMm(u ? *u : "ModelUnits", mm));
}
// "arial.ttf" is Arial; letters of single lines keep their ending.
std::string family(const std::string& font) {
  if (font.size() > 4 && sameName(font.substr(font.size() - 4), ".shx")) return font;
  const auto dot = font.rfind('.');
  std::string n = dot == std::string::npos ? font : font.substr(0, dot);
  return n.empty() || sameName(n, "arial") ? "Arial" : n;
}
std::string fontOf(const DimStyleDef& d, const Tables& t) {
  if (auto* f = more(d, "Font")) return *f;
  auto* s = t.textStyleDef(d.textStyle);
  return s ? family(s->font) : "Arial";
}
// What a setting is when the style does not say it: some follow another one.
std::string derived(const DimStyleDef& d, const std::string& key) {
  if (key == "Arrow2" || key == "LeaderArrow") return d.arrowType;
  if (key == "LeaderArrowSize") return num(d.arrow);
  if (key == "TextPlace" || key == "RadialTextPlace") return d.textAbove ? "Above" : "InLine";
  return standard(key);
}
void keep(DimStyleDef& d, const std::string& key, const std::string& v) {
  if (v == derived(d, key)) d.more.erase(key);
  else d.more[key] = v;
}
// The text style with this font, made when there is none.
void useFont(Tables& t, DimStyleDef& d, const std::string& font, bool bold, bool italic) {
  Annotation a;
  a.overrides["Font"] = font, a.overrides["Bold"] = bold ? "Yes" : "No", a.overrides["Italic"] = italic ? "Yes" : "No";
  bool lean = false;
  const std::string file = annotation::fontFile(a, lean);
  const double oblique = lean ? 12 * kPi / 180 : 0;
  auto fits = [&](const TextStyleDef& s) { return sameName(family(s.font), family(file)) && s.widthFactor == 1 && s.height == 0 && std::fabs(s.oblique - oblique) < 1e-9; };
  const TextStyleDef* have = t.textStyleDef(d.textStyle);
  if (!have || !fits(*have)) {
    have = nullptr;
    for (auto& s : t.textStyles) if (!have && fits(s)) have = &s;
  }
  if (have) d.textStyle = have->name;
  else {
    TextStyleDef s;
    const std::string base = font + (bold ? " Bold" : "") + (italic ? " Italic" : "");
    s.name = base;
    for (int n = 2; t.textStyleDef(s.name); ++n) s.name = base + " " + std::to_string(n);
    s.font = file.find('.') == std::string::npos ? file + ".ttf" : file;
    s.oblique = oblique;
    t.textStyles.push_back(s);
    d.textStyle = s.name;
  }
  d.more.erase("Font");
  if (fontOf(d, t) != font) d.more["Font"] = font;
  keep(d, "Bold", bold ? "Yes" : "No");
  keep(d, "Italic", italic ? "Yes" : "No");
}
Settings everything(const DimStyleDef& d, const Tables& t, bool paper) {
  const double mm = drawingMm(t);
  Settings s = d.more;
  s["TextHeight"] = num(d.text);
  s["ModelScale"] = num(d.scale * (paper ? 1 : mm));
  s["ArrowSize"] = num(d.arrow);
  s["TextGap"] = num(d.gap);
  s["ExtensionOffset"] = num(d.extOffset);
  s["ExtensionBeyond"] = num(d.extBeyond);
  s["BaselineSpacing"] = num(d.baseline);
  s["LengthFormat"] = formatOf(d.units);
  s["LengthFactor"] = num(d.lfac / ratio(d, mm, paper));
  s[fractions(d.units) ? "Fraction" : "Precision"] = fractions(d.units) ? fraction(d.precision) : std::to_string(d.precision);
  s["Prefix"] = d.prefix;
  s["Suffix"] = d.suffix;
  s["Arrow1"] = d.arrowType;
  s["TextAngle"] = d.textAligned ? "Aligned" : "Horizontal";
  s["TrailingZeros"] = d.zeroTrail ? "Yes" : "No";
  s["Font"] = fontOf(d, t);
  for (const char* k : {"Arrow2", "LeaderArrow", "LeaderArrowSize", "TextPlace", "RadialTextPlace"}) s.try_emplace(k, derived(d, k));
  return s;
}
}  // namespace

double unitsApart(const std::string& from, const std::string& to) {
  auto known = [](const std::string& u) { return u == "Millimeters" || units::drawingUnit(u) != LengthUnit::Millimetre; };
  return known(from) && known(to) ? unitToMm(units::drawingUnit(from)) / unitToMm(units::drawingUnit(to)) : 1;
}
double drawingMm(const Tables& t) { return unitToMm(units::drawingUnit(t.insunits)); }

Settings dimSettings(const DimStyleDef& d, const Tables& t, bool paper) {
  Settings s = everything(d, t, paper);
  std::erase_if(s, [](auto& k) { return k.second == standard(k.first); });
  return s;
}

void setDimSetting(Tables& t, DimStyleDef& d, const std::string& name, const std::string& value, bool paper) {
  auto* f = annotation::styleField(name);
  if (!f) throw std::runtime_error("there is no dimension setting called " + name);
  const std::string v = annotation::checked(*f, value), &key = f->key;
  const double mm = drawingMm(t);
  const Settings was = everything(d, t, paper);
  auto size = [&](double& to) { to = std::max(0.0, real(v)); };
  if (key == "TextHeight") size(d.text);
  else if (key == "ModelScale") d.scale = real(v) / (paper ? 1 : mm);
  else if (key == "ArrowSize") size(d.arrow);
  else if (key == "TextGap") size(d.gap);
  else if (key == "ExtensionOffset") size(d.extOffset);
  else if (key == "ExtensionBeyond") size(d.extBeyond);
  else if (key == "BaselineSpacing") size(d.baseline);
  else if (key == "Prefix") d.prefix = v;
  else if (key == "Suffix") d.suffix = v;
  else if (key == "Arrow1") d.arrowType = v;
  else if (key == "TextAngle") d.textAligned = v == "Aligned";
  else if (key == "TrailingZeros") d.zeroTrail = v == "Yes";
  else if (key == "TextPlace") {
    d.textAbove = v != "InLine";
    keep(d, key, v);
  } else if (key == "Font" || key == "Bold" || key == "Italic") {
    useFont(t, d, key == "Font" ? v : at(was, "Font"), (key == "Bold" ? v : at(was, "Bold")) == "Yes", (key == "Italic" ? v : at(was, "Italic")) == "Yes");
  } else if (key == "LengthFactor") d.lfac = real(v) * ratio(d, mm, paper);
  else if (key == "Precision" || key == "Fraction" || key == "LengthFormat" || key == "LengthUnits") {
    // These hang together: which of them a DWG's own numbers hold depends on the format.
    auto pick = [&](const char* k) { return key == k ? v : at(was, k); };
    d.units = key == "LengthFormat" ? unitsOf(v) : d.units;
    keep(d, "LengthUnits", pick("LengthUnits"));
    d.more.erase("Precision"), d.more.erase("Fraction");
    if (fractions(d.units)) d.precision = precisionOf(pick("Fraction")), keep(d, "Precision", pick("Precision"));
    else d.precision = std::clamp(int(real(pick("Precision"))), 0, 8), keep(d, "Fraction", pick("Fraction"));
    d.lfac = real(at(was, "LengthFactor")) * ratio(d, mm, paper);
  } else keep(d, key, v);
  // Settings that followed the one just changed keep what they were.
  for (const char* k : {"Arrow2", "LeaderArrow", "LeaderArrowSize", "RadialTextPlace"}) if (key != k) keep(d, k, at(was, k));
}

DimStyleDef dimStyleFrom(Tables& t, const std::string& name, const Settings& set) {
  DimStyleDef d;
  d.name = name;
  d.scale = 1 / drawingMm(t);
  // The units first, as others are counted in them.
  static const std::vector<std::string> first{"LengthUnits", "LengthFormat"};
  auto put = [&](const std::string& k, const std::string& v) { if (annotation::styleField(k)) setDimSetting(t, d, k, v); };
  put("Font", at(set, "Font"));
  for (auto& k : first) put(k, at(set, k));
  for (auto& [k, v] : set) if (k != "Font" && std::find(first.begin(), first.end(), k) == first.end()) put(k, v);
  return d;
}

std::string dimValue(const Entity& e, const Tables& t, const std::string& key) {
  if (auto i = e.own.find(key); i != e.own.end()) return i->second;
  return at(everything(t.dimStyleDef(e.style), t, !e.space.empty()), key);
}
double dimNumber(const Entity& e, const Tables& t, const std::string& key) { return real(dimValue(e, t, key)); }

void setOwn(Entity& e, const Tables& t, const std::string& name, const std::string& value) {
  auto* f = annotation::styleField(name);
  if (!f) throw std::runtime_error("there is no dimension setting called " + name);
  const bool words = f->kind == annotation::StyleField::Text;
  const std::string v = value.empty() && !words ? "" : annotation::checked(*f, value);
  e.own.erase(f->key);
  if ((!v.empty() || words) && v != dimValue(e, t, f->key)) e.own[f->key] = v;
  e.block.clear();
}

// ---- dimensions as annotations -----------------------------------------------------------------

Annotation noteOf(const Entity& e, const Tables& t) {
  const bool paper = !e.space.empty();
  const auto& def = t.dimStyleDef(e.style);
  Annotation a;
  a.style = def.name;
  a.styled = dimSettings(def, t, paper);
  switch (units::drawingUnit(t.insunits)) {
    case LengthUnit::Centimetre: a.styled["DocumentUnits"] = "Centimetres"; break;
    case LengthUnit::Metre: a.styled["DocumentUnits"] = "Metres"; break;
    case LengthUnit::Inch: a.styled["DocumentUnits"] = "Inches"; break;
    case LengthUnit::Foot: a.styled["DocumentUnits"] = "Feet"; break;
    default: a.styled["DocumentUnits"] = "Millimetres";
  }
  if (paper) a.styled["OnPage"] = "Yes";
  if (auto* s = t.textStyleDef(def.textStyle); s && s->widthFactor != 1 && !e.own.count("Font")) a.styled["WidthFactor"] = num(s->widthFactor);
  a.overrides = e.own;
  if (auto k = a.overrides.find("MeasureScale"); k != a.overrides.end()) a.measureScale = real(k->second), a.overrides.erase(k);
  a.text = e.text.empty() && e.type == EType::Dimension ? "<>" : e.text;
  auto p3 = [&](P2 p) { return Vec3{p.x, p.y, 0}; };
  auto add = [&](P2 p) { a.points.push_back(p3(p)); };
  auto moved = [&](std::size_t i) { if (e.v.size() > i) a.textAt = p3(e.p(i)); };
  a.plane.origin = p3(e.p());
  if (e.type == EType::Leader) {
    a.kind = "Leader";
    for (auto& v : e.v) add(v.p);
    if (e.height > 0) a.overrides["TextHeight"] = num(e.height * annotation::sizeMm(a) / annotation::number(a, "ModelScale"));
    return a;
  }
  if (e.dim == "Linear") {
    a.kind = "Rotated";
    for (int i = 0; i < 3; ++i) add(e.p(std::size_t(i)));
    add(e.p(0) + polar({}, e.rotation, std::max(1.0, dist(e.p(0), e.p(1)))));
    moved(3);
  } else if (e.dim == "Aligned") {
    a.kind = "Aligned";
    for (int i = 0; i < 3; ++i) add(e.p(std::size_t(i)));
    moved(3);
  } else if (e.dim == "Radius" || e.dim == "Diameter") {
    a.kind = e.dim;
    add(e.p(0)), add(e.p(1)), add(e.v.size() > 2 ? e.p(2) : e.p(1));
    // The arrow is where the text is pulled to.
    const P2 u = (e.v.size() > 2 ? e.p(2) - e.p(0) : P2{}).unit();
    if (u.len() > 0.5) a.points[1] = p3(e.p(0) + u * dist(e.p(0), e.p(1)));
    moved(3);
  } else if (e.dim == "Angular") {
    a.kind = "Angle";
    for (int i = 0; i < 4; ++i) add(e.p(std::size_t(i)));
    moved(4);
  } else if (e.dim == "ArcLength") {
    a.kind = "ArcLength";
    for (int i = 0; i < 4; ++i) add(e.p(std::size_t(i)));
    moved(4);
  } else if (e.dim == "Jogged") {
    a.kind = "Jogged";
    for (int i = 0; i < 5; ++i) add(e.p(std::size_t(i)));
  } else if (e.dim == "Ordinate") {
    // A leader that runs across reads the height, one that runs up the distance along; never below zero.
    a.kind = "Ordinate";
    const Xform own = Xform::rotate({}, -e.rotation);
    const P2 w = own(e.p(1) - e.p(0));
    P2 axis = polar({}, e.rotation + (std::fabs(w.x) >= std::fabs(w.y) ? kPi / 2 : 0), 1);
    if ((e.p(0) - e.p(2)).dot(axis) < 0) axis = -axis;
    add(e.p(2)), add(e.p(0)), add(e.p(1)), add(e.p(2) + axis);
    moved(3);
  }
  return a;
}

std::optional<Entity> entityOfNote(const Annotation& a, double mm) {
  const Vec3 n = a.plane.normal();
  if (n.z < 1 - 1e-9 || a.points.empty() || !(mm > 0)) return std::nullopt;
  const double z = a.points[0].z;
  for (auto& p : a.points) if (std::fabs(p.z - z) > 1e-6) return std::nullopt;
  Entity e;
  e.type = EType::Dimension;
  e.lift = std::fabs(z) < 1e-9 ? 0 : z / mm;
  e.style = a.style;
  e.own = a.overrides;
  if (a.measureScale != 1) e.own["MeasureScale"] = num(a.measureScale);
  e.text = a.text == "<>" ? "" : a.text;
  if (a.text.find("%<") != std::string::npos) return std::nullopt;
  auto p = [&](std::size_t i) { return P2{a.points[i].x / mm, a.points[i].y / mm}; };
  auto put = [&](std::size_t i) { e.v.push_back({p(i)}); };
  const std::size_t have = a.points.size();
  auto text = [&] { if (a.textAt) e.v.push_back({P2{a.textAt->x / mm, a.textAt->y / mm}}); };
  if (a.kind == "Leader" && have > 1 && !a.textAt) {
    e.type = EType::Leader;
    e.height = 0;
    for (std::size_t i = 0; i < have; ++i) put(i);
  } else if ((a.kind == "Linear" && have > 2) || (a.kind == "Rotated" && have > 3)) {
    const Vec3 d = a.kind == "Linear" ? drafting::linearAxis(a.plane, a.points[0], a.points[1], a.points[2]) : a.points[3] - a.points[0];
    e.dim = "Linear";
    e.rotation = std::atan2(d.y, d.x);
    put(0), put(1), put(2), text();
  } else if (a.kind == "Aligned" && have > 2) {
    e.dim = "Aligned";
    put(0), put(1), put(2), text();
  } else if ((a.kind == "Radius" || a.kind == "Diameter") && have > 2) {
    e.dim = a.kind;
    put(0), put(1), put(2), text();
  } else if ((a.kind == "Angle" || a.kind == "ArcLength") && have > 3) {
    e.dim = a.kind == "Angle" ? "Angular" : a.kind;
    put(0), put(1), put(2), put(3), text();
  } else if (a.kind == "Jogged" && have > 4) {
    e.dim = a.kind;
    for (std::size_t i = 0; i < 5; ++i) put(i);
  } else if (a.kind == "Ordinate" && have > 3) {
    const P2 axis = (p(3) - p(0)).unit(), off = p(2) - p(1);
    if (axis.len() < 0.5 || std::fabs(off.dot(axis.perp())) < std::fabs(off.dot(axis))) return std::nullopt;
    e.dim = a.kind;
    e.rotation = std::remainder(axis.angle(), kPi);
    if (std::fabs(std::fabs(e.rotation) - kPi / 2) < 1e-9) {   // along the drawing's own Y
      if (std::fabs(off.x) >= std::fabs(off.y)) e.rotation = 0;
    }
    put(1), put(2), put(0), text();
  } else return std::nullopt;
  return e;
}

// ---- numbers of a DWG ----------------------------------------------------------------------------

namespace {
const std::pair<const char*, const char*> kArrows[] = {{"Triangle", ""}, {"OpenArrow", "_Open30"}, {"OpenTriangle", "_ClosedBlank"}, {"Tick", "_ArchTick"},
                                                      {"Dot", "_DotSmall"}, {"OpenDot", "_Small"}, {"Rectangle", "_BoxFilled"}, {"None", "_None"}};
std::string blockOf(const std::string& arrow) {
  for (auto& [a, b] : kArrows) if (arrow == a) return b;
  return "";
}
std::string arrowOf(std::string b) {
  b = lower(b);
  if (!b.empty() && b[0] == '_') b.erase(0, 1);
  auto has = [&](const char* w) { return b.find(w) != std::string::npos; };
  return b == "none" ? "None" : has("tick") || has("oblique") || has("integral") ? "Tick" : b == "small" || has("dotblank") || has("origin") ? "OpenDot" : has("dot") ? "Dot"
         : has("closedblank") || has("datumblank") ? "OpenTriangle" : has("open") ? "OpenArrow" : has("box") ? "Rectangle" : "Triangle";
}
}  // namespace

static Codes codesNow(const DimStyleDef& d, const Tables& t) {
  const double mm = drawingMm(t);
  const Settings s = everything(d, t, false);
  auto yes = [&](const char* k) { return at(s, k) == "Yes"; };
  auto whole = [](int v) { return std::to_string(v); };
  Codes c;
  std::string suffix = d.suffix;
  if (yes("ShowUnits") && !feet(d.units)) {
    const double u = unitMm(at(s, "LengthUnits"), mm);
    suffix = (u == 10 ? " cm" : u == 1000 ? " m" : u == 25.4 ? "\"" : u == 304.8 ? "'" : " mm") + suffix;
  }
  c[3] = d.prefix.empty() && suffix.empty() ? "" : d.prefix + "<>" + suffix;
  c[40] = fine(d.scale), c[41] = fine(d.arrow), c[42] = fine(d.extOffset), c[43] = fine(d.baseline), c[44] = fine(d.extBeyond);
  c[45] = fine(real(at(s, "RoundTo")) * (feet(d.units) ? unitMm(at(s, "LengthUnits"), mm) / 25.4 : 1));
  c[46] = fine(real(at(s, "LineBeyond")));
  c[47] = fine(real(at(s, "ToleranceUpper"))), c[48] = fine(real(at(s, "ToleranceLower")));
  const double fixed = real(at(s, "ExtensionLength"));
  c[290] = whole(fixed > 0);
  if (fixed > 0) c[49] = fine(fixed);
  const std::string& tol = at(s, "Tolerance");
  c[71] = whole(tol == "Symmetrical" || tol == "Deviation"), c[72] = whole(tol == "Limits");
  if (tol == "Symmetrical") c[48] = c[47];
  c[73] = c[74] = whole(!d.textAligned);
  c[75] = whole(!yes("ExtensionLine1")), c[76] = whole(!yes("ExtensionLine2"));
  c[77] = at(s, "TextPlace") == "Below" ? "4" : whole(d.textAbove);
  c[78] = whole((feet(d.units) ? 3 : 0) | (yes("LeadingZero") ? 0 : 4) | (d.zeroTrail ? 0 : 8));   // no 0 feet, but 0 inches
  c[140] = fine(d.text);
  const std::string& cen = at(s, "CentreMark");
  c[141] = cen == "None" ? "0" : fine(real(at(s, "CentreMarkSize")) * (cen == "MarkAndLines" ? -1 : 1));
  c[144] = fine(d.lfac);
  c[146] = fine(real(at(s, "ToleranceHeight")));
  c[147] = fine(d.gap);
  c[170] = whole(yes("Alternate"));
  if (yes("Alternate")) {
    const int u = unitsOf(at(s, "AltFormat"));
    c[143] = fine(mm * real(at(s, "LengthFactor")) / (feet(u) ? 25.4 : unitMm(at(s, "AltUnits"), mm)) / (d.lfac != 0 ? d.lfac : 1));
    c[171] = whole(fractions(u) ? precisionOf(at(s, "AltFraction")) : int(real(at(s, "AltPrecision"))));
    c[273] = whole(u);
  }
  c[174] = whole(at(s, "TextFit") == "Inside");
  const std::string& ang = at(s, "AngleFormat");
  c[179] = at(s, "AnglePrecision");
  c[271] = whole(d.precision), c[272] = at(s, "TolerancePrecision");
  c[275] = ang == "DegMinSec" ? "1" : ang == "Gradians" ? "2" : ang == "Radians" ? "3" : "0";
  c[277] = whole(d.units);
  c[278] = at(s, "DecimalMark") == "Comma" ? "44" : "46";
  // Ticks at both ends have a size of their own; any other arrow is a block.
  const bool ticks = d.arrowType == "Tick" && at(s, "Arrow2") == "Tick";
  c[142] = ticks ? fine(d.arrow * 0.5) : "0";
  c[340] = d.textStyle;
  c[341] = blockOf(at(s, "LeaderArrow"));
  c[343] = ticks ? "" : blockOf(d.arrowType), c[344] = ticks ? "" : blockOf(at(s, "Arrow2"));
  return c;
}

Codes dimCodes(const DimStyleDef& d, const Tables& t) {
  Codes c = codesNow(d, t);
  if (d.came.empty()) return c;
  // What says the same as it did when the file was opened stays as the file had it.
  const Codes file = readCodes(d.came);
  Tables q = t;
  DimStyleDef was;
  was.textStyle = d.textStyle;
  applyCodes(q, was, file);
  if (auto u = d.more.find("LengthUnits"); u != d.more.end()) was.more["LengthUnits"] = u->second;
  const Codes then = codesNow(was, q);
  for (auto& [k, v] : file) {
    const auto i = c.find(k);
    const auto j = then.find(k);
    if (i == c.end() || (j != then.end() && j->second == i->second)) c[k] = v;
  }
  return c;
}

void applyCodes(Tables& t, DimStyleDef& d, const Codes& c) {
  auto has = [&](int k) { return c.count(k) != 0; };
  auto str = [&](int k) { auto i = c.find(k); return i == c.end() ? std::string() : i->second; };
  auto n = [&](int k) { return real(str(k)); };
  auto set = [&](const char* k, const std::string& v) { try { setDimSetting(t, d, k, v); } catch (const std::exception&) {} };
  if (has(277)) d.units = std::clamp(int(n(277)), 1, 6);
  if (has(271)) d.precision = std::clamp(int(n(271)), 0, 8);
  if (has(144) && n(144) != 0) d.lfac = std::fabs(n(144));
  if (has(3)) {
    const std::string p = str(3);
    const auto i = p.find("<>");
    d.prefix = i == std::string::npos ? "" : p.substr(0, i);
    d.suffix = i == std::string::npos ? p : p.substr(i + 2);
  }
  if (has(40) && n(40) > 0) d.scale = n(40);
  if (has(41)) d.arrow = std::max(0.0, n(41));
  if (has(42)) d.extOffset = n(42);
  if (has(43)) d.baseline = n(43);
  if (has(44)) d.extBeyond = n(44);
  if (has(140) && n(140) > 0) d.text = n(140);
  if (has(147)) d.gap = std::fabs(n(147));
  if (has(340) && t.textStyleDef(str(340))) d.textStyle = t.textStyleDef(str(340))->name, d.more.erase("Font"), d.more.erase("Bold"), d.more.erase("Italic");
  if (has(73)) d.textAligned = n(73) == 0;
  if (has(77)) d.textAbove = n(77) != 0, keep(d, "TextPlace", n(77) == 4 ? "Below" : derived(d, "TextPlace"));
  if (has(78)) {
    const int z = int(n(78));
    d.zeroTrail = !(z & 8);
    set("LeadingZero", z & 4 ? "No" : "Yes");
  }
  if (has(45)) set("RoundTo", str(45));
  if (has(46)) set("LineBeyond", str(46));
  if (has(47)) set("ToleranceUpper", str(47));
  if (has(48)) set("ToleranceLower", str(48));
  if (has(290)) set("ExtensionLength", n(290) != 0 && has(49) ? str(49) : "0");
  if (has(71) || has(72)) set("Tolerance", n(72) != 0 ? "Limits" : n(71) == 0 ? "None" : n(47) == n(48) ? "Symmetrical" : "Deviation");
  if (has(75)) set("ExtensionLine1", n(75) != 0 ? "No" : "Yes");
  if (has(76)) set("ExtensionLine2", n(76) != 0 ? "No" : "Yes");
  if (has(141)) {
    set("CentreMark", n(141) == 0 ? "None" : n(141) < 0 ? "MarkAndLines" : "Mark");
    if (n(141) != 0) set("CentreMarkSize", num(std::fabs(n(141))));
  }
  if (has(146) && n(146) > 0) set("ToleranceHeight", str(146));
  if (has(170)) {
    set("Alternate", n(170) != 0 ? "Yes" : "No");
    if (n(170) != 0 && has(143) && n(143) > 0) {
      const int u = int(n(273));
      const double mm = drawingMm(t), per = mm / (n(143) * (d.lfac != 0 ? d.lfac : 1)) * real(at(everything(d, t, false), "LengthFactor"));
      set("AltFormat", formatOf(u));
      if (!feet(u)) for (const char* k : {"Millimetres", "Centimetres", "Metres", "Inches", "Feet"}) if (std::fabs(unitMm(k, 0) - per) < 1e-3 * per) set("AltUnits", k);
      if (has(171)) set(fractions(u) ? "AltFraction" : "AltPrecision", fractions(u) ? fraction(int(n(171))) : str(171));
    }
  }
  if (has(174)) set("TextFit", n(174) != 0 ? "Inside" : "Auto");
  if (has(179)) set("AnglePrecision", n(179) < 0 ? std::to_string(d.precision) : str(179));
  if (has(272)) set("TolerancePrecision", str(272));
  if (has(275)) set("AngleFormat", n(275) == 1 ? "DegMinSec" : n(275) == 2 ? "Gradians" : n(275) == 3 ? "Radians" : "Degrees");
  if (has(278)) set("DecimalMark", n(278) == 44 ? "Comma" : "Point");
  if (has(142) || has(343)) {
    const bool ticks = n(142) > 0;
    const std::string one = ticks ? "Tick" : arrowOf(str(343)), two = ticks ? "Tick" : has(344) ? arrowOf(str(344)) : one;
    d.arrowType = one;
    keep(d, "Arrow2", two);
    if (has(341)) keep(d, "LeaderArrow", arrowOf(str(341)));
  }
}

std::string writeCodes(const Codes& c) {
  std::string o;
  for (auto& [k, v] : c) {
    if (!o.empty()) o += ';';
    o += std::to_string(k) + "=";
    for (char ch : v) o += ch == ';' ? "%3B" : ch == '%' ? "%25" : std::string(1, ch);
  }
  return o;
}
namespace {
std::string plainWord(std::string v) {
  for (auto [a, b] : {std::pair{"%3B", ";"}, std::pair{"%3D", "="}, std::pair{"%25", "%"}})
    for (std::size_t p = 0; (p = v.find(a, p)) != std::string::npos; ++p) v.replace(p, 3, b);
  return v;
}
void pairs(const std::string& s, const std::function<void(const std::string&, const std::string&)>& f) {
  for (std::size_t a = 0; a < s.size();) {
    const std::size_t e = std::min(s.find(';', a), s.size()), q = s.find('=', a);
    if (q != std::string::npos && q < e) f(s.substr(a, q - a), plainWord(s.substr(q + 1, e - q - 1)));
    a = e + 1;
  }
}
}  // namespace
Codes readCodes(const std::string& s) {
  Codes c;
  pairs(s, [&](const std::string& k, const std::string& v) { if (int n = std::atoi(k.c_str()); n > 0) c[n] = v; });
  return c;
}
std::string writeSettings(const Settings& s) {
  std::string o;
  for (auto& [k, v] : s) {
    if (!o.empty()) o += ';';
    o += k + "=";
    for (char ch : v) o += ch == ';' ? "%3B" : ch == '%' ? "%25" : std::string(1, ch);
  }
  return o;
}
Settings readSettings(const std::string& s) {
  Settings o;
  pairs(s, [&](const std::string& k, const std::string& v) {
    if (k == "MeasureScale") { if (real(v) > 0) o[k] = v; return; }
    auto* f = annotation::styleField(k);
    if (!f) return;
    try { o[f->key] = annotation::checked(*f, v); } catch (const std::exception&) {}
  });
  return o;
}

Settings dwgCannot(const Settings& s) {
  static const std::set<std::string> can{"TextHeight", "ModelScale", "Font", "ExtensionLine1", "ExtensionLine2", "ExtensionBeyond", "ExtensionOffset", "ExtensionLength", "LineBeyond", "BaselineSpacing",
    "CentreMark", "TextPlace", "TextAngle", "TextGap", "Prefix", "Suffix", "ArrowSize", "LengthFormat", "RoundTo", "LeadingZero", "TrailingZeros", "DecimalMark", "LengthFactor",
    "Alternate", "Tolerance", "ToleranceUpper", "ToleranceLower", "TolerancePrecision", "ToleranceHeight", "AngleFormat", "AnglePrecision", "MeasureScale"};
  Settings o;
  const bool fr = fractions(unitsOf(at(s, "LengthFormat")));
  for (auto& [k, v] : s) {
    if (can.count(k)) continue;
    if ((k == "Precision" && !fr) || (k == "Fraction" && fr)) continue;
    if (k == "CentreMarkSize" && at(s, "CentreMark") != "None") continue;
    if (k == "TextFit" && v == "Inside") continue;
    if (at(s, "Alternate") == "Yes") {
      const int u = unitsOf(at(s, "AltFormat"));
      if (k == "AltFormat" || k == (fractions(u) ? "AltFraction" : "AltPrecision") || (k == "AltUnits" && !feet(u))) continue;
    }
    if ((k == "Arrow1" || k == "Arrow2" || k == "LeaderArrow") && v != "ShortTriangle" && v != "LongTriangle") continue;
    o[k] = v;
  }
  return o;
}

namespace {
DimStyleDef dressed(const Entity& e, Tables& t) {
  DimStyleDef d = t.dimStyleDef(e.style);
  const bool paper = !e.space.empty();
  for (const char* k : {"LengthUnits", "LengthFormat"}) if (auto i = e.own.find(k); i != e.own.end()) setDimSetting(t, d, k, i->second, paper);
  for (auto& [k, v] : e.own)
    if (k == "MeasureScale") d.lfac *= real(v);
    else if (k != "LengthUnits" && k != "LengthFormat") setDimSetting(t, d, k, v, paper);
  return d;
}
}  // namespace

Codes ownCodes(const Entity& e, const Tables& tables) {
  if (e.own.empty()) return {};
  Tables t = tables;
  const Codes was = dimCodes(t.dimStyleDef(e.style), t);
  Codes now = dimCodes(dressed(e, t), t);
  std::erase_if(now, [&](auto& c) { auto i = was.find(c.first); return i != was.end() && i->second == c.second; });
  if (now.count(340) && !tables.textStyleDef(now[340])) now.erase(340);
  return now;
}

void ownFromCodes(Entity& e, const Tables& tables, const Codes& c) {
  if (c.empty()) return;
  Tables t = tables;
  const bool paper = !e.space.empty();
  const DimStyleDef& was = tables.dimStyleDef(e.style);
  DimStyleDef d = was;
  Codes all = c;
  // Those that only mean something together.
  const Codes base = dimCodes(was, tables);
  auto also = [&](std::initializer_list<int> g) {
    if (std::none_of(g.begin(), g.end(), [&](int k) { return c.count(k) != 0; })) return;
    for (int k : g) if (auto i = base.find(k); i != base.end()) all.emplace(k, i->second);
  };
  also({47, 48, 71, 72}), also({49, 290}), also({142, 343, 344}), also({143, 170, 171, 273}), also({277, 271});
  applyCodes(t, d, all);
  const Settings a = everything(was, tables, paper), b = everything(d, t, paper);
  for (auto& [k, v] : b) if (at(a, k) != v) e.own[k] = v;
  for (auto& [k, v] : a) if (!b.count(k) && v != standard(k)) e.own[k] = standard(k);
  if (e.type == EType::Dimension && !c.count(341)) e.own.erase("LeaderArrow"), e.own.erase("LeaderArrowSize");
}

}  // namespace ak::draft
