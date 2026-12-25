// Akriti core: annotation styles and how figures are written.
#include <akriti/annotation.hpp>
#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/geometry.hpp>
#include <akriti/layouts.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <numeric>
#include <stdexcept>

namespace ak::annotation {

namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string gFile;
const std::vector<std::string> kUnits{"ModelUnits", "Millimetres", "Centimetres", "Metres", "Inches", "Feet"};
const std::vector<std::string> kLengthFormats{"Decimal", "Fractional", "FeetInches", "FeetDecimalInches"};
const std::vector<std::string> kFractions{"1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64"};
}  // namespace

std::string kindName(const std::string& kind) {
  static const std::map<std::string, std::string> n = {
      {"Text", "text"}, {"Leader", "leader"}, {"Table", "table"}, {"Dot", "text dot"}, {"CentreMark", "centre mark"},
      {"Linear", "linear dimension"}, {"Aligned", "aligned dimension"}, {"Rotated", "rotated dimension"}, {"Radius", "radius dimension"},
      {"Diameter", "diameter dimension"}, {"Angle", "angle dimension"}, {"ArcLength", "arc length dimension"}, {"Jogged", "jogged radius dimension"}, {"Ordinate", "ordinate dimension"}, {"Area", "area"},
      {"Volume", "volume"}, {"CurveLength", "curve length"}};
  auto it = n.find(kind);
  return it == n.end() ? "annotation" : it->second;
}

const std::vector<StyleField>& styleFields() {
  using F = StyleField;
  static const std::vector<F> fields = [] {
    std::vector<F> f;
    auto add = [&](const char* g, const char* key, const char* label, F::Kind k, const char* def, std::vector<std::string> ch = {}) {
      f.push_back({key, g, label, k, def, std::move(ch)});
    };
    const char* g = "Text";
    add(g, "TextHeight", "Height", F::Number, "3.5");
    add(g, "Font", "Font", F::Font, "Arial");
    add(g, "Bold", "Bold", F::Toggle, "No");
    add(g, "Italic", "Italic", F::Toggle, "No");
    add(g, "ModelScale", "Scale in the model (times every size)", F::Number, "1");
    add(g, "LineSpacing", "Line spacing (times the height)", F::Number, "1.6");
    add(g, "HorizontalAlign", "Text sits", F::List, "Left", {"Left", "Center", "Right"});
    add(g, "VerticalAlign", "Point is at its", F::List, "Bottom", {"Top", "Middle", "Bottom"});
    add(g, "WrapWidth", "Wrap at width (0 = no)", F::Number, "0");
    add(g, "Mask", "Mask behind text", F::List, "None", {"None", "Background", "Colour"});
    add(g, "MaskColour", "Mask colour", F::Colour, "#ffffff");
    add(g, "MaskMargin", "Mask margin", F::Number, "1");
    add(g, "MaskFrame", "Frame", F::List, "None", {"None", "Rectangle", "Capsule"});
    g = "Dimension lines";
    add(g, "ExtensionLine1", "First extension", F::Toggle, "Yes");
    add(g, "ExtensionLine2", "Second extension", F::Toggle, "Yes");
    add(g, "ExtensionBeyond", "Extension past line", F::Number, "1.75");
    add(g, "ExtensionOffset", "Gap at the object", F::Number, "1.4");
    add(g, "ExtensionLength", "Fixed extension (0 = full length)", F::Number, "0");
    add(g, "LineBeyond", "Line past the ends", F::Number, "0");
    add(g, "BaselineSpacing", "Baseline spacing", F::Number, "8");
    add(g, "CentreMark", "Centre mark", F::List, "None", {"None", "Mark", "MarkAndLines"});
    add(g, "CentreMarkSize", "Centre mark size", F::Number, "2.5");
    g = "Dimension text";
    add(g, "TextPlace", "Text", F::List, "Above", {"Above", "InLine", "Below"});
    add(g, "TextAngle", "Text turns", F::List, "Aligned", {"Aligned", "Horizontal"});
    add(g, "RadialTextPlace", "Radius text", F::List, "Above", {"Above", "InLine", "Below"});
    add(g, "RadialTextAngle", "Radius text turns", F::List, "Horizontal", {"Aligned", "Horizontal"});
    add(g, "TextGap", "Gap to the line", F::Number, "1.2");
    add(g, "TextFit", "When there's no room", F::List, "Auto", {"Auto", "Inside", "Right", "Left"});
    add(g, "Prefix", "Before the figure", F::Text, "");
    add(g, "Suffix", "After the figure", F::Text, "");
    g = "Arrows";
    add(g, "Arrow1", "First arrow", F::List, "Triangle", arrowNames());
    add(g, "Arrow2", "Second arrow", F::List, "Triangle", arrowNames());
    add(g, "ArrowSize", "Size", F::Number, "3");
    add(g, "ArrowFit", "Arrows", F::List, "Auto", {"Auto", "Inside", "Outside"});
    add(g, "LeaderArrow", "Leader arrow", F::List, "Triangle", arrowNames());
    add(g, "LeaderArrowSize", "Leader arrow size", F::Number, "3");
    g = "Lengths";
    add(g, "LengthUnits", "Units", F::List, "ModelUnits", kUnits);
    add(g, "LengthFormat", "Written as", F::List, "Decimal", kLengthFormats);
    add(g, "Precision", "Decimal places", F::Number, "1");
    add(g, "Fraction", "Smallest fraction", F::List, "1/16", kFractions);
    add(g, "RoundTo", "Round to (0 = no)", F::Number, "0");
    add(g, "LeadingZero", "Zero before the point", F::Toggle, "Yes");
    add(g, "TrailingZeros", "Zeros at the end", F::Toggle, "No");
    add(g, "DecimalMark", "Decimal mark", F::List, "Point", {"Point", "Comma"});
    add(g, "ShowUnits", "Write the unit", F::Toggle, "No");
    add(g, "LengthFactor", "Multiply lengths by", F::Number, "1");
    g = "Second units";
    add(g, "Alternate", "Show second units", F::Toggle, "No");
    add(g, "AltUnits", "Units", F::List, "Inches", kUnits);
    add(g, "AltFormat", "Written as", F::List, "FeetInches", kLengthFormats);
    add(g, "AltPrecision", "Decimal places", F::Number, "2");
    add(g, "AltFraction", "Smallest fraction", F::List, "1/16", kFractions);
    add(g, "AltRoundTo", "Round to (0 = no)", F::Number, "0");
    add(g, "AltBelow", "Below the line", F::Toggle, "No");
    add(g, "AltPrefix", "Before", F::Text, " [");
    add(g, "AltSuffix", "After", F::Text, "]");
    g = "Tolerance";
    add(g, "Tolerance", "Tolerance", F::List, "None", {"None", "Symmetrical", "Deviation", "Limits"});
    add(g, "ToleranceUpper", "Upper", F::Number, "0");
    add(g, "ToleranceLower", "Lower", F::Number, "0");
    add(g, "TolerancePrecision", "Decimal places", F::Number, "2");
    add(g, "ToleranceHeight", "Height (times the text)", F::Number, "0.6");
    g = "Angles";
    add(g, "AngleFormat", "Written as", F::List, "Degrees", {"Degrees", "DegMinSec", "Radians", "Gradians"});
    add(g, "AnglePrecision", "Decimal places", F::Number, "1");
    add(g, "AngleRoundTo", "Round to (0 = no)", F::Number, "0");
    g = "Areas and volumes";
    add(g, "AreaUnits", "Units", F::List, "ModelUnits", kUnits);
    add(g, "AreaPrecision", "Decimal places", F::Number, "2");
    g = "Ordinates";
    add(g, "Kink1", "Bend, from the text", F::Number, "3");
    add(g, "Kink2", "Length of the slope", F::Number, "3");
    g = "Leaders";
    add(g, "LeaderLine", "Line", F::List, "Straight", {"Straight", "Curved", "None"});
    add(g, "Landing", "Level line at text", F::Toggle, "Yes");
    add(g, "LandingLength", "Its length", F::Number, "3");
    add(g, "LeaderTextPlace", "Text", F::List, "Middle", {"Middle", "Above"});
    add(g, "LeaderTextAngle", "Text turns", F::List, "Horizontal", {"Aligned", "Horizontal"});
    return f;
  }();
  return fields;
}

const StyleField* styleField(const std::string& key) {
  static const std::map<std::string, const StyleField*> by = [] {
    std::map<std::string, const StyleField*> m;
    for (auto& f : styleFields()) m[lower(f.key)] = &f;
    return m;
  }();
  auto it = by.find(lower(key));
  return it == by.end() ? nullptr : it->second;
}

std::string checked(const StyleField& f, const std::string& v) {
  auto fail = [&](const std::string& what) { throw std::runtime_error(f.label + ": " + what); };
  switch (f.kind) {
    case StyleField::Toggle: {
      auto l = lower(v);
      if (l == "yes" || l == "on" || l == "true" || l == "1") return "Yes";
      if (l == "no" || l == "off" || l == "false" || l == "0") return "No";
      fail("Yes or No");
      break;
    }
    case StyleField::List: {
      for (auto& c : f.choices)
        if (lower(c) == lower(v)) return c;
      std::string all;
      for (auto& c : f.choices) all += (all.empty() ? "" : ", ") + c;
      fail("one of " + all);
      break;
    }
    case StyleField::Number: {
      char* end = nullptr;
      double d = std::strtod(v.c_str(), &end);
      if (v.empty() || end != v.c_str() + v.size() || !std::isfinite(d)) fail("a number");
      static const char* positive[] = {"TextHeight", "ModelScale", "LineSpacing", "LengthFactor", "ArrowSize", "LeaderArrowSize", "ToleranceHeight"};
      for (auto* p : positive)
        if (f.key == p && d <= 0) fail("more than 0");
      static const char* notNegative[] = {"WrapWidth", "MaskMargin", "Precision", "AltPrecision", "TolerancePrecision", "AnglePrecision", "AreaPrecision", "RoundTo", "AltRoundTo", "AngleRoundTo"};
      for (auto* p : notNegative)
        if (f.key == p && d < 0) fail("0 or more");
      break;
    }
    case StyleField::Colour: return Color::fromHex(v).toHex();
    default: break;
  }
  return v;
}

// ---- styles in a document ----------------------------------------------------------------------

std::vector<AnnotationStyle> styles(const Document& doc) {
  auto all = doc.state().annotationStyles;
  if (std::none_of(all.begin(), all.end(), [](auto& s) { return s.name == "Default"; })) all.insert(all.begin(), AnnotationStyle{});
  return all;
}
const AnnotationStyle* find(const Document& doc, const std::string& name) {
  for (auto& s : doc.state().annotationStyles)
    if (s.name == name) return &s;
  for (auto& s : doc.state().annotationStyles)
    if (lower(s.name) == lower(name)) return &s;
  return nullptr;
}
Settings settings(const Document& doc, const std::string& name) {
  auto* s = find(doc, name);
  return s ? s->set : Settings{};
}

namespace {
void redraw(Document& doc, const std::function<bool(const Annotation&)>& which, const std::function<void(Annotation&)>& change = {}) {
  for (auto id : doc.objectIds()) {
    auto o = doc.get(id);
    if (!o->annotation || !which(*o->annotation)) continue;
    Object n = *o;
    if (change) change(*n.annotation);
    resolve(doc, *n.annotation);
    n.shape = drafting::build(*n.annotation);
    if (n.annotation == o->annotation) continue;
    doc.replace(id, n);
  }
}
}  // namespace

void put(Document& doc, const AnnotationStyle& style) {
  AnnotationStyle s = style;
  if (s.name.empty()) throw std::runtime_error("the style needs a name");
  for (auto it = s.set.begin(); it != s.set.end();) {
    auto* f = styleField(it->first);
    if (!f || it->second == f->standard) it = s.set.erase(it);
    else ++it;
  }
  Transaction tx(doc, "Annotation style");
  doc.editState("Annotation style", [&](Document::State& st) {
    for (auto& e : st.annotationStyles)
      if (e.name == s.name) {
        e = s;
        return;
      }
    st.annotationStyles.push_back(s);
  });
  redraw(doc, [&](const Annotation& a) { return a.style == s.name; });
}

void rename(Document& doc, const std::string& from, const std::string& to) {
  if (to.empty()) throw std::runtime_error("the style needs a name");
  if (from == "Default") throw std::runtime_error("the Default style keeps its name");
  for (auto& s : styles(doc))
    if (s.name != from && lower(s.name) == lower(to)) throw std::runtime_error("there is a style called " + to + " already");
  Transaction tx(doc, "Rename annotation style");
  doc.editState("Rename annotation style", [&](Document::State& st) {
    for (auto& e : st.annotationStyles)
      if (e.name == from) e.name = to;
    if (st.annotationStyle == from) st.annotationStyle = to;
  });
  redraw(doc, [&](const Annotation& a) { return a.style == from; }, [&](Annotation& a) { a.style = to; });
}

void remove(Document& doc, const std::string& name, const std::string& instead) {
  if (name == "Default") throw std::runtime_error("the Default style stays");
  Transaction tx(doc, "Delete annotation style");
  doc.editState("Delete annotation style", [&](Document::State& st) {
    std::erase_if(st.annotationStyles, [&](auto& e) { return e.name == name; });
    if (st.annotationStyle == name) st.annotationStyle = instead;
  });
  redraw(doc, [&](const Annotation& a) { return a.style == name; }, [&](Annotation& a) { a.style = instead; });
}

void setCurrent(Document& doc, const std::string& name) {
  std::string n;
  for (auto& s : styles(doc))
    if (s.name == name || (n.empty() && lower(s.name) == lower(name))) n = s.name;
  if (n.empty()) throw std::runtime_error("there is no annotation style called " + name);
  doc.editState("Annotation style", [&](Document::State& st) { st.annotationStyle = n; });
}

std::string freeName(const Document& doc, const std::string& base) {
  auto all = styles(doc);
  auto taken = [&](const std::string& n) { return std::any_of(all.begin(), all.end(), [&](auto& s) { return lower(s.name) == lower(n); }); };
  if (!taken(base)) return base;
  for (int i = 2;; ++i)
    if (auto n = base + " " + std::to_string(i); !taken(n)) return n;
}

const std::vector<AnnotationStyle>& starters() {
  static const std::vector<AnnotationStyle> s{
      {"Millimetres 1:1", {{"TextHeight", "2.5"}, {"ArrowSize", "2.5"}, {"LeaderArrowSize", "2.5"}, {"LengthUnits", "Millimetres"}, {"Precision", "0"}}},
      {"Millimetres 1:10", {{"TextHeight", "2.5"}, {"ArrowSize", "2.5"}, {"LeaderArrowSize", "2.5"}, {"ModelScale", "10"}, {"LengthUnits", "Millimetres"}, {"Precision", "0"}}},
      {"Millimetres 1:20", {{"TextHeight", "2.5"}, {"ArrowSize", "2.5"}, {"LeaderArrowSize", "2.5"}, {"ModelScale", "20"}, {"LengthUnits", "Millimetres"}, {"Precision", "0"}}},
      {"Millimetres 1:50", {{"TextHeight", "2.5"}, {"Arrow1", "Tick"}, {"Arrow2", "Tick"}, {"ArrowSize", "2"}, {"LeaderArrowSize", "2.5"}, {"ModelScale", "50"}, {"LengthUnits", "Millimetres"}, {"Precision", "0"}}},
      {"Metres 1:100", {{"TextHeight", "2.5"}, {"Arrow1", "Tick"}, {"Arrow2", "Tick"}, {"ArrowSize", "2"}, {"LeaderArrowSize", "2.5"}, {"ModelScale", "100"}, {"LengthUnits", "Metres"}, {"Precision", "2"}, {"TrailingZeros", "Yes"}}},
      {"Feet and inches 1:10", {{"TextHeight", "2.5"}, {"ArrowSize", "2.5"}, {"LeaderArrowSize", "2.5"}, {"ModelScale", "10"}, {"LengthUnits", "Feet"}, {"LengthFormat", "FeetInches"}, {"Fraction", "1/8"}, {"AreaUnits", "Feet"}}},
      {"Feet and inches 1:50", {{"TextHeight", "2.5"}, {"Arrow1", "Tick"}, {"Arrow2", "Tick"}, {"ArrowSize", "2"}, {"LeaderArrowSize", "2.5"}, {"ModelScale", "50"}, {"LengthUnits", "Feet"}, {"LengthFormat", "FeetInches"}, {"Fraction", "1/2"}, {"AreaUnits", "Feet"}}},
      {"Millimetres with feet", {{"TextHeight", "2.5"}, {"ArrowSize", "2.5"}, {"LeaderArrowSize", "2.5"}, {"ModelScale", "20"}, {"LengthUnits", "Millimetres"}, {"Precision", "0"}, {"Alternate", "Yes"}, {"AltUnits", "Feet"}, {"AltFormat", "FeetInches"}, {"AltFraction", "1/8"}, {"AltBelow", "Yes"}, {"AltPrefix", ""}, {"AltSuffix", ""}}},
  };
  return s;
}

// ---- one annotation -------------------------------------------------------------------------

std::string value(const Annotation& a, const std::string& key) {
  if (auto it = a.overrides.find(key); it != a.overrides.end()) return it->second;
  if (auto it = a.styled.find(key); it != a.styled.end()) return it->second;
  auto* f = styleField(key);
  return f ? f->standard : "";
}
double number(const Annotation& a, const std::string& key) { return std::strtod(value(a, key).c_str(), nullptr); }
bool on(const Annotation& a, const std::string& key) { return value(a, key) == "Yes"; }

void override_(Annotation& a, const std::string& key, const std::string& v) {
  auto* f = styleField(key);
  if (!f) throw std::runtime_error("there is no annotation setting called " + key);
  std::string c = v.empty() && f->kind != StyleField::Text ? "" : checked(*f, v);
  a.overrides.erase(f->key);
  if ((!v.empty() || f->kind == StyleField::Text) && c != value(a, f->key)) a.overrides[f->key] = c;
}

namespace {
const char* unitWord(LengthUnit u) {
  switch (u) {
    case LengthUnit::Centimetre: return "Centimetres";
    case LengthUnit::Metre: return "Metres";
    case LengthUnit::Inch: return "Inches";
    case LengthUnit::Foot: return "Feet";
    default: return "Millimetres";
  }
}
std::string today(const std::string& format) {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  static const std::pair<const char*, const char*> parts[] = {{"yyyy", "%Y"}, {"MMMM", "%B"}, {"MMM", "%b"}, {"MM", "%m"}, {"dddd", "%A"}, {"ddd", "%a"},
                                                              {"dd", "%d"}, {"yy", "%y"}, {"HH", "%H"}, {"hh", "%I"}, {"mm", "%M"}, {"tt", "%p"}};
  std::string out;
  for (std::size_t i = 0; i < format.size();) {
    bool hit = false;
    for (auto& [k, f] : parts)
      if (format.compare(i, std::strlen(k), k) == 0) {
        char b[64];
        std::strftime(b, sizeof b, f, &tm);
        out += b, i += std::strlen(k), hit = true;
        break;
      }
    if (!hit) out += format[i++];
  }
  return out;
}

// The arguments of Name("a","b"), quotes taken off.
std::vector<std::string> arguments(const std::string& s) {
  std::vector<std::string> out;
  auto a = s.find('('), b = s.rfind(')');
  if (a == std::string::npos || b == std::string::npos || b <= a + 1) return out;
  std::string cur;
  bool quoted = false;
  for (std::size_t i = a + 1; i < b; ++i) {
    char c = s[i];
    if (c == '"' || c == '\'') quoted = !quoted;
    else if (c == ',' && !quoted) out.push_back(cur), cur.clear();
    else if (c != ' ' || quoted || !cur.empty()) cur += c;
  }
  out.push_back(cur);
  return out;
}

ObjectPtr named(const Document& doc, const std::string& s) {
  if (s.empty()) return nullptr;
  if (s[0] == '#') return doc.get(ObjectId(std::strtoull(s.c_str() + 1, nullptr, 10)));
  for (auto id : doc.objectIds())
    if (auto o = doc.get(id); o->name == s) return o;
  return nullptr;
}

double areaOf(const TopoDS_Shape& s) {
  return classify(s) == GeomKind::Curve ? geom::area(geom::planarSurface({s}).shape) : geom::area(s);
}

std::optional<Attribute> attributeOf(const std::string& code) {
  std::string name = lower(code.substr(0, code.find('(')));
  while (!name.empty() && name.back() == ' ') name.pop_back();
  auto arg = arguments(code);
  if (name == "usertext" && !arg.empty() && lower(arg[0]) == "block") arg.erase(arg.begin());
  else if (name != "blockattributetext") return std::nullopt;
  if (arg.empty() || arg[0].empty()) return std::nullopt;
  arg.resize(std::max<std::size_t>(arg.size(), 3));
  return Attribute{arg[0], arg[1], arg[2]};
}

std::string fieldValue(const Document& doc, const Annotation& a, const std::string& code) {
  std::string name = lower(code.substr(0, code.find('(')));
  while (!name.empty() && name.back() == ' ') name.pop_back();
  if (auto k = attributeOf(code)) return k->standard.empty() ? "<" + k->key + ">" : k->standard;  // outside a use
  auto arg = arguments(code);
  auto at = [&](std::size_t i) { return i < arg.size() ? arg[i] : std::string(); };
  if (name == "date" || name == "datemodified") return today(at(0).empty() ? "dd/MM/yyyy" : at(0));
  if (name == "filename") return gFile.empty() ? "Untitled" : gFile.substr(gFile.find_last_of("/\\") + 1);
  if (name == "modelunits") return unitName(doc.state().units);
  if (name == "notes") return doc.state().notes.count("Notes") ? doc.state().notes.at("Notes") : "";
  if (name == "documenttext") return doc.state().notes.count(at(0)) ? doc.state().notes.at(at(0)) : "????";
  if (name == "pagename" || name == "pagenumber" || name == "numpages") {
    auto& ls = doc.state().layouts;
    if (name == "numpages") return std::to_string(ls.size());
    auto on = a.styled.find("OnPage");               // the text's own page, whichever is open
    LayoutId page = on == a.styled.end() ? 0 : LayoutId(std::strtoul(on->second.c_str(), nullptr, 10));
    if (!page) page = doc.view().layout;
    for (std::size_t i = 0; i < ls.size(); ++i)
      if (ls[i].id == page) return name == "pagename" ? ls[i].name : std::to_string(i + 1);
    return "????";
  }
  auto o = named(doc, at(0));
  if (!o) return "????";
  if (name == "usertext") return o->userText.count(at(1)) ? o->userText.at(at(1)) : "????";
  if (name == "objectname") return o->name;
  if (name == "layername") return doc.layerPath(o->layer);
  try {
    if (name == "area") return formatArea(a, areaOf(o->drafting && o->drafting->fill ? o->drafting->fill->region : o->shape));
    if (name == "volume") return formatVolume(a, geom::volume(o->shape));
    if (name == "curvelength" || name == "length") return formatLength(a, geom::length(o->shape));
    if (name == "pointcoordinate") {
      Vec3 p = geom::boundingBox(o->shape, true).center();
      auto k = lower(at(1));
      auto f = [&](double v) { return formatLength(a, v); };
      return k == "x" ? f(p.x) : k == "y" ? f(p.y) : k == "z" ? f(p.z) : f(p.x) + ", " + f(p.y) + ", " + f(p.z);
    }
  } catch (const std::exception&) {
  }
  return "????";
}
std::vector<std::string> fieldsOf(const std::string& text) {
  std::vector<std::string> out;
  for (std::size_t p = 0; (p = text.find("%<", p)) != std::string::npos;) {
    auto e = text.find(">%", p);
    if (e == std::string::npos) break;
    out.push_back(text.substr(p + 2, e - p - 2));
    p = e + 2;
  }
  return out;
}
}  // namespace

void setFileName(const std::string& path) { gFile = path; }
std::vector<Attribute> attributes(const std::string& text) {
  std::vector<Attribute> out;
  for (auto& f : fieldsOf(text))
    if (auto k = attributeOf(f)) out.push_back(*k);
  return out;
}
bool fillAttributes(std::string& text, const std::map<std::string, std::string>& words) {
  bool any = false;
  for (std::size_t p = 0; (p = text.find("%<", p)) != std::string::npos;) {
    const auto e = text.find(">%", p);
    if (e == std::string::npos) break;
    auto k = attributeOf(text.substr(p + 2, e - p - 2));
    if (!k) {
      p = e + 2;
      continue;
    }
    auto it = words.find(k->key);
    std::string now = it != words.end() ? it->second : k->standard;
    if (now.empty()) now = "<" + k->key + ">";   // still to be said; a space leaves the place blank
    text.replace(p, e + 2 - p, now), p += now.size(), any = true;
  }
  return any;
}
bool hasFields(const std::string& text) { return text.find("%<") != std::string::npos; }

void resolve(const Document& doc, Annotation& a) {
  if (!find(doc, a.style) && a.style != "Default") {
    // A style that came with a pasted object stays with it as its own settings.
    for (auto& [k, v] : a.styled) a.overrides.emplace(k, v);
    a.style = "Default";
  }
  auto page = a.styled.find("OnPage");
  const std::string onPage = page == a.styled.end() ? "" : page->second;   // the page's number
  a.styled = settings(doc, a.style);
  a.styled["DocumentUnits"] = unitWord(doc.state().units);
  if (!onPage.empty()) a.styled["OnPage"] = onPage;
  if (a.kind == "Area" || a.kind == "Volume" || a.kind == "CurveLength") {
    double sum = 0;
    bool any = false;
    for (auto id : a.refs) {
      auto o = doc.get(refObject(id));
      if (!o) continue;
      try {
        auto s = shapeOfRef(doc, id);
        sum += a.kind == "Area" ? areaOf(o->drafting && o->drafting->fill ? o->drafting->fill->region : s)
               : a.kind == "Volume" ? geom::volume(s) : geom::length(s);
        any = true;
      } catch (const std::exception&) {
      }
    }
    if (any) a.value = sum;
  }
  a.fields.clear();
  for (auto& f : fieldsOf(a.text)) {
    auto own = layouts::userField(doc, a, f);
    a.fields[f] = own ? *own : fieldValue(doc, a, f);
  }
}

int refresh(Document& doc, const std::set<ObjectId>& changed) {
  int n = 0;
  for (auto id : doc.objectIds()) {
    auto o = doc.get(id);
    if (!o->annotation) continue;
    const Annotation& a = *o->annotation;
    if (a.refs.empty() && !hasFields(a.text)) continue;
    if (!changed.empty() && !hasFields(a.text) &&
        std::none_of(a.refs.begin(), a.refs.end(), [&](ObjectId r) { return changed.count(refObject(r)) > 0; }))
      continue;
    Object c = *o;
    if (c.space != 0) c.annotation->styled["OnPage"] = std::to_string(c.space);
    resolve(doc, *c.annotation);
    if (c.annotation->value == a.value && c.annotation->fields == a.fields && c.annotation->styled == a.styled) continue;
    c.shape = drafting::build(*c.annotation);
    doc.replace(id, c);
    ++n;
  }
  return n;
}

// ---- figures -----------------------------------------------------------------------------------

namespace {
double mmOf(const Annotation& a, std::string u) {
  if (u == "ModelUnits") {
    auto it = a.styled.find("DocumentUnits");
    u = it == a.styled.end() ? "Millimetres" : it->second;
  }
  return u == "Centimetres" ? 10 : u == "Metres" ? 1000 : u == "Inches" ? 25.4 : u == "Feet" ? 304.8 : 1;
}
const char* shortUnit(double mm) { return mm == 10 ? " cm" : mm == 1000 ? " m" : mm == 25.4 ? "\"" : mm == 304.8 ? "'" : " mm"; }

std::string decimal(const Annotation& a, double v, int places) {
  char b[64];
  places = std::clamp(places, 0, 9);
  if (std::abs(v) < 0.5 * std::pow(10.0, -places)) v = 0;  // no "-0"
  std::snprintf(b, sizeof b, "%.*f", places, v);
  std::string s = b;
  if (s.find('.') != std::string::npos && !on(a, "TrailingZeros")) {
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
  }
  if (!on(a, "LeadingZero")) {
    if (s.rfind("0.", 0) == 0) s.erase(0, 1);
    if (s.rfind("-0.", 0) == 0) s.erase(1, 1);
  }
  if (value(a, "DecimalMark") == "Comma")
    if (auto p = s.find('.'); p != std::string::npos) s[p] = ',';
  return s;
}
double rounded(double v, double to) { return to > 0 ? std::round(v / to) * to : v; }
int denominator(const std::string& f) {
  auto p = f.find('/');
  return p == std::string::npos ? 1 : std::max(1, std::atoi(f.c_str() + p + 1));
}
}  // namespace

std::string fraction(double v, int den, bool zero) {
  long long n = std::llround(std::abs(v) * den);
  long long whole = n / den, rest = n % den;
  std::string s = v < 0 && n ? "-" : "";
  if (whole || !rest || zero) s += std::to_string(whole);
  if (rest) {
    long long g = std::gcd(rest, (long long)den);
    s += std::string(whole || zero ? " " : "") + std::to_string(rest / g) + "/" + std::to_string(den / g);
  }
  return s;
}

double modelMm(const Annotation& a) { return mmOf(a, "ModelUnits"); }
double sizeMm(const Annotation& a) { return a.styled.count("OnPage") ? 1 : modelMm(a); }

std::string formatLength(const Annotation& a, double length, bool alt) {
  // A dimension of paper itself (on a page, not through a detail) measures mm.
  const double mm = length * (a.styled.count("OnPage") && a.measureScale == 1 ? 1 : modelMm(a));
  const double per = mmOf(a, value(a, alt ? "AltUnits" : "LengthUnits"));
  const std::string how = value(a, alt ? "AltFormat" : "LengthFormat");
  const int places = int(number(a, alt ? "AltPrecision" : "Precision"));
  const int den = denominator(value(a, alt ? "AltFraction" : "Fraction"));
  double v = rounded(mm * number(a, "LengthFactor") / per, number(a, alt ? "AltRoundTo" : "RoundTo"));
  if (how == "FeetInches" || how == "FeetDecimalInches") {
    double in = v * per / 25.4;
    const bool minus = in < 0;
    in = std::abs(in);
    // Round first, so 11 15/16 and a bit becomes a foot and not 12 inches.
    in = how == "FeetInches" ? std::round(in * den) / den : std::round(in * std::pow(10, places)) / std::pow(10, places);
    long long ft = (long long)std::floor(in / 12 + 1e-9);
    double rest = std::max(0.0, in - 12.0 * double(ft));
    std::string inches = (how == "FeetInches" ? fraction(rest, den) : decimal(a, rest, places)) + "\"";
    return std::string(minus ? "-" : "") + (ft ? std::to_string(ft) + "'-" : "") + inches;
  }
  std::string s = how == "Fractional" ? fraction(v, den) : decimal(a, v, places);
  return on(a, "ShowUnits") ? s + shortUnit(per) : s;
}

std::string formatAngle(const Annotation& a, double deg) {
  const std::string how = value(a, "AngleFormat");
  const int places = int(number(a, "AnglePrecision"));
  deg = rounded(deg, number(a, "AngleRoundTo"));
  if (how == "Radians") return decimal(a, deg * std::acos(-1.0) / 180, places) + "r";
  if (how == "Gradians") return decimal(a, deg / 0.9, places) + "g";
  if (how == "DegMinSec") {
    long long s = std::llround(std::abs(deg) * 3600);
    std::string out = (deg < 0 ? "-" : "") + std::to_string(s / 3600) + "\xC2\xB0";
    if (s % 3600) out += std::to_string(s / 60 % 60) + "'";
    if (s % 60) out += std::to_string(s % 60) + "\"";
    return out;
  }
  return decimal(a, deg, places) + "\xC2\xB0";
}

std::string formatArea(const Annotation& a, double area) {
  const double mm2 = area * modelMm(a) * modelMm(a);
  double u = mmOf(a, value(a, "AreaUnits")), f = number(a, "LengthFactor");
  const char* n = u == 304.8 ? " sq ft" : u == 25.4 ? " sq in" : u == 1000 ? " m\xC2\xB2" : u == 10 ? " cm\xC2\xB2" : " mm\xC2\xB2";
  return decimal(a, mm2 * f * f / (u * u), int(number(a, "AreaPrecision"))) + n;
}
std::string formatVolume(const Annotation& a, double volume) {
  const double mm3 = volume * modelMm(a) * modelMm(a) * modelMm(a);
  double u = mmOf(a, value(a, "AreaUnits")), f = number(a, "LengthFactor");
  const char* n = u == 304.8 ? " cu ft" : u == 25.4 ? " cu in" : u == 1000 ? " m\xC2\xB3" : u == 10 ? " cm\xC2\xB3" : " mm\xC2\xB3";
  return decimal(a, mm3 * f * f * f / (u * u * u), int(number(a, "AreaPrecision"))) + n;
}

}  // namespace ak::annotation
