#include "annotation_internal.hpp"
#include <akriti/draft/text.hpp>
#include <akriti/commands.hpp>
#include <akriti/drafting.hpp>
#include <akriti/hatching.hpp>
#include <akriti/plotting.hpp>

#if AKRITI_HAVE_3DM

#include "io_3dm_notes.hpp"

#include "note_json.hpp"
#include "occt_util.hpp"
#include "on_convert.hpp"

#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>

namespace ak::notes3dm {

namespace {

using Settings = std::map<std::string, std::string>;
using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;
constexpr const wchar_t* kKey = L"Akriti";
const std::string kDefaultName = AK_APP_NAME " Default";  // "Default" is openNURBS's own

std::string utf8(const ON_wString& w) {
  ON_String s(w);
  return s.Array() ? std::string(s.Array()) : std::string();
}
ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }
std::string num(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.9g", std::abs(v) < 1e-12 ? 0 : v);
  return b;
}
std::string yes(bool b) { return b ? "Yes" : "No"; }
ON_3dPoint P(const Vec3& v) { return ON_3dPoint(v.x, v.y, v.z); }
ON_3dVector V(const Vec3& v) { return ON_3dVector(v.x, v.y, v.z); }
Vec3 vec(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }
Vec3 vec(const ON_3dVector& p) { return {p.x, p.y, p.z}; }
ON_Plane planeOf(const Vec3& o, const Vec3& x, const Vec3& n) { return ON_Plane(P(o), V(x), V(n.cross(x))); }

// ---- the difference list
bool alike(const json& a, const json& b) {
  if (a.is_number() && b.is_number()) {
    double x = a.get<double>(), y = b.get<double>();
    return std::abs(x - y) <= 1e-7 * std::max({1.0, std::abs(x), std::abs(y)});
  }
  if (a.type() != b.type()) return false;
  if (a.is_array() || a.is_object()) {
    if (a.size() != b.size()) return false;
    if (a.is_array()) {
      for (std::size_t i = 0; i < a.size(); ++i)
        if (!alike(a[i], b[i])) return false;
      return true;
    }
    for (auto& [k, v] : a.items())
      if (!b.contains(k) || !alike(v, b[k])) return false;
    return true;
  }
  return a == b;
}
json at(const json& j, const std::string& k) { return j.contains(k) ? j[k] : json(); }
json differences(const json& file, const json& ours) {
  json d = json::object();
  for (auto* j : {&file, &ours})
    for (auto& [k, v] : j->items())
      if (!d.contains(k) && !alike(at(file, k), at(ours, k))) d[k] = json::array({at(file, k), at(ours, k)});
  return d;
}
void applyDifferences(json& j, const std::string& text) {
  if (text.empty() || std::getenv("AKRITI_3DM_PLAIN")) return;  // the variable: read as if Rhino had made the file
  json d = json::parse(text, nullptr, false);
  if (!d.is_object()) return;
  for (auto& [k, v] : d.items()) {
    if (!v.is_array() || v.size() != 2 || !alike(at(j, k), v[0])) continue;
    if (v[1].is_null()) j.erase(k);
    else j[k] = v[1];
  }
}

// ---- settings of a style, Akriti's words and Rhino's
struct Pair {
  const char* ours;
  int theirs;
};
int find(std::initializer_list<Pair> l, const std::string& v, int other = 0) {
  for (auto& p : l)
    if (v == p.ours) return p.theirs;
  return other;
}
std::string find(std::initializer_list<Pair> l, int v) {
  for (auto& p : l)
    if (v == p.theirs) return p.ours;
  return l.begin()->ours;
}
using AT = ON_Arrowhead::arrow_type;
const std::initializer_list<Pair> kArrows{{"Triangle", int(AT::SolidTriangle)}, {"ShortTriangle", int(AT::ShortTriangle)}, {"LongTriangle", int(AT::LongTriangle)},
                                          {"LongTriangle", int(AT::LongerTriangle)}, {"OpenArrow", int(AT::OpenArrow)}, {"Tick", int(AT::Tick)}, {"Dot", int(AT::Dot)},
                                          {"Rectangle", int(AT::Rectangle)}, {"None", int(AT::None)}, {"OpenTriangle", int(AT::SolidTriangle)}, {"OpenDot", int(AT::Dot)}};
const std::initializer_list<Pair> kPlaces{{"Above", 0}, {"InLine", 1}, {"Below", 2}}, kTurns{{"Horizontal", 0}, {"Aligned", 1}, {"Aligned", 2}},
    kFit{{"Auto", 0}, {"Inside", 1}, {"Right", 2}, {"Left", 3}, {"Right", 4}, {"Left", 5}}, kArrowFit{{"Auto", 0}, {"Inside", 1}, {"Outside", 2}},
    kCentre{{"None", 0}, {"Mark", 1}, {"MarkAndLines", 2}}, kTolerance{{"None", 0}, {"Symmetrical", 1}, {"Deviation", 2}, {"Limits", 3}},
    kAngles{{"Degrees", 0}, {"DegMinSec", 1}, {"Radians", 2}, {"Gradians", 3}}, kLeader{{"None", 0}, {"Straight", 1}, {"Curved", 2}},
    kAcross{{"Left", 0}, {"Center", 1}, {"Right", 2}, {"Left", 3}}, kFrames{{"None", 0}, {"Rectangle", 1}, {"Capsule", 2}};

struct Display {
  const char *units, *format;
  ON_DimStyle::LengthDisplay as;
};
using LD = ON_DimStyle::LengthDisplay;
constexpr Display kDisplays[] = {{"ModelUnits", "Decimal", LD::ModelUnits}, {"Millimetres", "Decimal", LD::Millmeters}, {"Centimetres", "Decimal", LD::Centimeters},
                                 {"Metres", "Decimal", LD::Meters}, {"Inches", "Decimal", LD::InchesDecimal}, {"Inches", "Fractional", LD::InchesFractional},
                                 {"Feet", "Decimal", LD::FeetDecimal}, {"Feet", "FeetInches", LD::FeetAndInches}, {"Inches", "FeetInches", LD::FeetAndInches},
                                 {"ModelUnits", "FeetInches", LD::FeetAndInches}, {"Feet", "FeetDecimalInches", LD::FeetAndInches}};
LD displayOf(const std::string& units, const std::string& format) {
  for (auto& d : kDisplays)
    if (units == d.units && format == d.format) return d.as;
  for (auto& d : kDisplays)
    if (units == d.units) return d.as;
  return LD::ModelUnits;
}
bool fractional(LD d) { return d == LD::InchesFractional || d == LD::FeetAndInches; }
int powerOf(const std::string& fraction) {  // "1/16" is 2 to the minus 4
  auto p = fraction.find('/');
  int den = p == std::string::npos ? 1 : std::atoi(fraction.c_str() + p + 1), n = 0;
  while (den > 1) den /= 2, ++n;
  return n;
}
std::string fractionOf(int power) { return power <= 0 ? "1" : "1/" + std::to_string(1 << std::min(power, 6)); }

using TV = ON::TextVerticalAlignment;
const std::initializer_list<Pair> kLeaderPlaces{{"Middle", int(TV::Middle)}, {"Above", int(TV::Bottom)}, {"Above", int(TV::BottomOfBoundingBox)}, {"Top", int(TV::Top)}, {"FirstLine", int(TV::MiddleOfTop)}, {"LastLine", int(TV::MiddleOfBottom)}};

// A style object that says what the settings say. Lengths in mm.
void write(ON_DimStyle& s, const Settings& set) {
  Annotation a;  // the standard values, with the settings over them
  a.styled = set;
  auto v = [&](const char* k) { return annotation::value(a, k); };
  auto n = [&](const char* k) { return annotation::number(a, k); };
  auto on = [&](const char* k) { return annotation::on(a, k); };
  s.SetUnitSystem(ON::LengthUnitSystem::Millimeters);
  s.SetTextHeight(n("TextHeight"));
  if (const ON_Font* f = ON_Font::GetManagedFont(wide(v("Font")).Array(), on("Bold"), on("Italic"))) s.SetFont(*f);
  s.SetDimScale(n("ModelScale"));
  s.SetLineSpaceScale(n("LineSpacing") / 1.6);
  s.SetTextHorizontalAlignment(ON::TextHorizontalAlignment(find(kAcross, v("HorizontalAlign"))));
  const auto up = v("VerticalAlign");
  s.SetTextVerticalAlignment(up == "Top" ? ON::TextVerticalAlignment::Top : up == "Middle" ? ON::TextVerticalAlignment::Middle : ON::TextVerticalAlignment::Bottom);
  s.SetDrawTextMask(v("Mask") != "None" || v("MaskFrame") != "None");
  s.SetMaskFillType(v("Mask") == "Colour" ? ON_TextMask::MaskType::MaskColor : ON_TextMask::MaskType::BackgroundColor);
  const Color c = Color::fromHex(v("MaskColour"), Color{255, 255, 255});
  s.SetMaskColor(ON_Color(c.r, c.g, c.b));
  s.SetMaskBorder(n("MaskMargin"));
  s.SetMaskFrameType(ON_TextMask::MaskFrame(find(kFrames, v("MaskFrame"))));
  s.SetSuppressExtension1(!on("ExtensionLine1"));
  s.SetSuppressExtension2(!on("ExtensionLine2"));
  s.SetExtExtension(n("ExtensionBeyond"));
  s.SetExtOffset(n("ExtensionOffset"));
  s.SetFixedExtensionLenOn(n("ExtensionLength") > 0);
  if (n("ExtensionLength") > 0) s.SetFixedExtensionLen(n("ExtensionLength"));
  s.SetDimExtension(n("LineBeyond"));
  s.SetForceDimLine(on("LineBetween"));
  s.SetDrawForward(on("ReadsFromBehind"));
  s.SetTextOrientation(on("FaceView") ? ON::TextOrientation::InView : ON::TextOrientation::InPlane);
  s.SetStackFractionFormat(on("StackFractions") ? ON_DimStyle::stack_format::StackHorizontal : ON_DimStyle::stack_format::None);
  s.SetStackHeightScale(n("FractionHeight"));
  s.SetBaselineSpacing(n("BaselineSpacing"));
  s.SetCenterMarkStyle(ON_DimStyle::centermark_style(find(kCentre, v("CentreMark"))));
  s.SetCenterMark(n("CentreMarkSize"));
  s.SetDimTextLocation(ON_DimStyle::TextLocation(find(kPlaces, v("TextPlace"))));
  s.SetDimTextAngleStyle(ON_DimStyle::ContentAngleStyle(find(kTurns, v("TextAngle"))));
  s.SetDimRadialTextLocation(ON_DimStyle::TextLocation(find(kPlaces, v("RadialTextPlace"))));
  s.SetDimRadialTextAngleStyle(ON_DimStyle::ContentAngleStyle(find(kTurns, v("RadialTextAngle"))));
  s.SetTextGap(n("TextGap"));
  s.SetTextFit(ON_DimStyle::text_fit(find(kFit, v("TextFit"))));
  s.SetArrowType1(AT(find(kArrows, v("Arrow1"))));
  s.SetArrowType2(AT(find(kArrows, v("Arrow2"))));
  s.SetArrowSize(n("ArrowSize"));
  s.SetArrowFit(ON_DimStyle::arrow_fit(find(kArrowFit, v("ArrowFit"))));
  s.SetLeaderArrowType(AT(find(kArrows, v("LeaderArrow"))));
  s.SetLeaderArrowSize(n("LeaderArrowSize"));
  const LD main = displayOf(v("LengthUnits"), v("LengthFormat")), alt = displayOf(v("AltUnits"), v("AltFormat"));
  s.SetDimensionLengthDisplay(main);
  s.SetLengthResolution(fractional(main) ? powerOf(v("Fraction")) : int(n("Precision")));
  s.SetRoundOff(n("RoundTo"));
  s.SetZeroSuppress(ON_DimStyle::suppress_zero((on("LeadingZero") ? 0 : 1) | (on("TrailingZeros") ? 0 : 2)));
  s.SetDecimalSeparator(v("DecimalMark") == "Comma" ? L',' : L'.');
  s.SetLengthFactor(n("LengthFactor"));
  s.SetPrefix(wide(v("Prefix")).Array());
  std::string suffix = v("Suffix");
  if (on("ShowUnits")) {  // Rhino writes a unit only as part of the text round the figure
    Annotation with = a, without = a;
    with.styled["ShowUnits"] = "Yes", without.styled["ShowUnits"] = "No";
    suffix = annotation::formatLength(with, 1000).substr(annotation::formatLength(without, 1000).size()) + suffix;
  }
  s.SetSuffix(wide(suffix).Array());
  s.SetAlternate(on("Alternate"));
  s.SetAlternateDimensionLengthDisplay(alt);
  s.SetAlternateLengthResolution(fractional(alt) ? powerOf(v("AltFraction")) : int(n("AltPrecision")));
  s.SetAlternateRoundOff(n("AltRoundTo"));
  s.SetAlternateBelow(on("AltBelow"));
  s.SetAlternatePrefix(wide(v("AltPrefix")).Array());
  s.SetAlternateSuffix(wide(v("AltSuffix")).Array());
  s.SetToleranceFormat(ON_DimStyle::tolerance_format(find(kTolerance, v("Tolerance"))));
  s.SetToleranceUpperValue(n("ToleranceUpper"));
  s.SetToleranceLowerValue(n("ToleranceLower"));
  s.SetToleranceResolution(int(n("TolerancePrecision")));
  s.SetToleranceHeightScale(n("ToleranceHeight"));
  s.SetAngleFormat(ON_DimStyle::angle_format(find(kAngles, v("AngleFormat"))));
  s.SetAngleResolution(int(n("AnglePrecision")));
  s.SetAngleRoundOff(n("AngleRoundTo"));
  s.SetLeaderCurveType(ON_DimStyle::leader_curve_type(find(kLeader, v("LeaderLine"))));
  s.SetLeaderHasLanding(on("Landing"));
  s.SetLeaderLandingLength(n("LandingLength"));
  s.SetLeaderTextVerticalAlignment(ON::TextVerticalAlignment(find(kLeaderPlaces, v("LeaderTextPlace"))));
  s.SetLeaderContentAngleStyle(ON_DimStyle::ContentAngleStyle(find(kTurns, v("LeaderTextAngle"))));
}

// What a Rhino style says, in Akriti's settings; every field Rhino has is there. `mm`: one of the model's units.
Settings read(const ON_DimStyle& s, double mm) {
  double k = ON::UnitScale(s.UnitSystem(), ON::LengthUnitSystem::Millimeters);
  if (s.UnitSystem() == ON::LengthUnitSystem::None || s.UnitSystem() == ON::LengthUnitSystem::Unset || !(k > 0)) k = mm;
  Settings o;
  auto length = [&](const char* key, double v) { o[key] = num(v * k); };
  length("TextHeight", s.TextHeight());
  const ON_Font& f = s.Font();
  std::string face = utf8(f.FamilyName());
  if (face.empty()) face = utf8(f.WindowsLogfontName());
  if (!face.empty()) o["Font"] = face;
  o["Bold"] = yes(f.IsBold());
  o["Italic"] = yes(f.IsItalic());
  o["ModelScale"] = num(s.DimScale() > 0 ? s.DimScale() : 1);
  o["LineSpacing"] = num((s.LineSpaceScale() > 0 ? s.LineSpaceScale() : 1) * 1.6);
  o["HorizontalAlign"] = find(kAcross, int(s.TextHorizontalAlignment()));
  const auto up = s.TextVerticalAlignment();
  o["VerticalAlign"] = up <= ON::TextVerticalAlignment::BottomOfTop ? "Top" : up == ON::TextVerticalAlignment::Middle ? "Middle" : "Bottom";
  o["MaskFrame"] = s.DrawTextMask() ? find(kFrames, int(s.MaskFrameType())) : "None";
  o["Mask"] = !s.DrawTextMask() ? "None" : s.MaskFillType() == ON_TextMask::MaskType::MaskColor ? "Colour" : "Background";
  const ON_Color c = s.MaskColor();
  o["MaskColour"] = Color{std::uint8_t(c.Red()), std::uint8_t(c.Green()), std::uint8_t(c.Blue())}.toHex();
  length("MaskMargin", s.MaskBorder());
  o["ExtensionLine1"] = yes(!s.SuppressExtension1());
  o["ExtensionLine2"] = yes(!s.SuppressExtension2());
  length("ExtensionBeyond", s.ExtExtension());
  length("ExtensionOffset", s.ExtOffset());
  length("ExtensionLength", s.FixedExtensionLenOn() ? s.FixedExtensionLen() : 0);
  length("LineBeyond", s.DimExtension());
  o["LineBetween"] = yes(s.ForceDimLine());
  o["ReadsFromBehind"] = yes(s.DrawForward());
  o["FaceView"] = yes(s.TextOrientation() == ON::TextOrientation::InView);
  o["StackFractions"] = yes(s.StackFractionFormat() != ON_DimStyle::stack_format::None);
  if (s.StackHeightScale() > 0) o["FractionHeight"] = num(s.StackHeightScale());
  length("BaselineSpacing", s.BaselineSpacing());
  o["CentreMark"] = find(kCentre, int(s.CenterMarkStyle()));
  length("CentreMarkSize", s.CenterMark());
  o["TextPlace"] = find(kPlaces, int(s.DimTextLocation()));
  o["TextAngle"] = find(kTurns, int(s.DimTextAngleStyle()));
  o["RadialTextPlace"] = find(kPlaces, int(s.DimRadialTextLocation()));
  o["RadialTextAngle"] = find(kTurns, int(s.DimRadialTextAngleStyle()));
  length("TextGap", s.TextGap());
  o["TextFit"] = find(kFit, int(s.TextFit()));
  o["Arrow1"] = s.SuppressArrow1() ? "None" : find(kArrows, int(s.ArrowType1()));
  o["Arrow2"] = s.SuppressArrow2() ? "None" : find(kArrows, int(s.ArrowType2()));
  length("ArrowSize", s.ArrowSize());
  o["ArrowFit"] = find(kArrowFit, int(s.ArrowFit()));
  o["LeaderArrow"] = find(kArrows, int(s.LeaderArrowType()));
  length("LeaderArrowSize", s.LeaderArrowSize());
  auto display = [&](LD d, int places, const char* units, const char* format, const char* precision, const char* fraction) {
    for (auto& x : kDisplays)
      if (x.as == d) {
        o[units] = x.units, o[format] = x.format;
        break;
      }
    if (d == LD::ModelUnits) {  // the file's model units, which are millimetres once it is here
      auto unit = std::abs(mm - 10) < 1e-6 ? "Centimetres" : std::abs(mm - 1000) < 1e-6 ? "Metres" : std::abs(mm - 25.4) < 1e-6 ? "Inches" : std::abs(mm - 304.8) < 1e-6 ? "Feet" : "ModelUnits";
      o[units] = unit;
    }
    if (fractional(d)) o[fraction] = fractionOf(places);
    else o[precision] = std::to_string(std::max(0, places));
  };
  display(s.DimensionLengthDisplay(), s.LengthResolution(), "LengthUnits", "LengthFormat", "Precision", "Fraction");
  display(s.AlternateDimensionLengthDisplay(), s.AlternateLengthResolution(), "AltUnits", "AltFormat", "AltPrecision", "AltFraction");
  o["RoundTo"] = num(s.RoundOff());
  const auto zeros = unsigned(s.ZeroSuppress());
  o["LeadingZero"] = yes(!(zeros & 1));
  o["TrailingZeros"] = yes(!(zeros & 2));
  o["DecimalMark"] = s.DecimalSeparator() == L',' ? "Comma" : "Point";
  o["LengthFactor"] = num(s.LengthFactor() > 0 ? s.LengthFactor() : 1);
  o["Prefix"] = utf8(s.Prefix());
  o["Suffix"] = utf8(s.Suffix());
  o["Alternate"] = yes(s.Alternate());
  o["AltRoundTo"] = num(s.AlternateRoundOff());
  o["AltBelow"] = yes(s.AlternateBelow());
  o["AltPrefix"] = utf8(s.AlternatePrefix());
  o["AltSuffix"] = utf8(s.AlternateSuffix());
  o["Tolerance"] = find(kTolerance, int(s.ToleranceFormat()));
  o["ToleranceUpper"] = num(s.ToleranceUpperValue());
  o["ToleranceLower"] = num(s.ToleranceLowerValue());
  o["TolerancePrecision"] = std::to_string(s.ToleranceResolution());
  o["ToleranceHeight"] = num(s.ToleranceHeightScale());
  o["AngleFormat"] = find(kAngles, int(s.AngleFormat()));
  o["AnglePrecision"] = std::to_string(s.AngleResolution());
  o["AngleRoundTo"] = num(s.AngleRoundOff());
  o["LeaderLine"] = find(kLeader, int(s.LeaderCurveType()));
  o["Landing"] = yes(s.LeaderHasLanding());
  length("LandingLength", s.LeaderLandingLength());
  o["LeaderTextPlace"] = s.LeaderTextVerticalAlignment() == ON::TextVerticalAlignment::BottomOfTop ? "FirstLine" : find(kLeaderPlaces, int(s.LeaderTextVerticalAlignment()));
  o["LeaderTextAngle"] = find(kTurns, int(s.LeaderContentAngleStyle()));
  return o;
}
// Only what differs from Akriti's standard values, in a form its own checks accept.
Settings tidy(const Settings& all) {
  Settings o;
  for (auto& [k, v] : all) {
    auto* f = annotation::styleField(k);
    if (!f) continue;
    std::string c = v;
    if (f->kind != annotation::StyleField::Text) try {
        c = annotation::checked(*f, v);
      } catch (const std::exception&) {
        continue;
      }
    if (c != f->standard) o[k] = c;
  }
  return o;
}

// ---- object numbers and Rhino's ids, inside %<...>% fields
std::string mapFields(const std::string& text, const std::function<std::string(const std::string&)>& f) {
  std::string out;
  std::size_t p = 0;
  while (true) {
    auto a = text.find("%<", p), b = a == std::string::npos ? a : text.find(">%", a);
    if (b == std::string::npos) return out + text.substr(p);
    out += text.substr(p, a - p) + f(text.substr(a, b + 2 - a));
    p = b + 2;
  }
}
std::string idText(const ON_UUID& u) {
  ON_String s;
  return ON_UuidToString(u, s);
}

// Lines to and from Rhino's text.
ON_wString textOut(const std::string& s) { return wide(s); }
std::string textIn(const ON_wString& w) {
  std::string s = utf8(w), o;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '\r') o += s[i];
    else if (i + 1 >= s.size() || s[i + 1] != '\n') o += '\n';
  }
  while (!o.empty() && o.back() == '\n') o.pop_back();
  return o;
}

// The words of a Rhino text with what looks different in them, or as they are when all of it looks the same.
std::string formatted(const ON_Annotation& n, const std::string& plain) {
  auto* content = n.Text();
  auto* runs = content ? content->TextRuns(true) : nullptr;
  if (!runs) return plain;
  using R = ON_TextRun::RunType;
  int first = -1;
  bool mixed = false;
  std::string out, bare;
  int look = 0, base = 0;
  auto change = [&](int to) {
    static const std::pair<int, const char*> tags[] = {{1, "b"}, {2, "i"}, {4, "u"}};
    for (auto& [bit, t] : tags)
      if ((look & bit) != (to & bit)) out += std::string("<") + (to & bit ? "" : "/") + t + ">";
    look = to;
  };
  auto lookOf = [](const ON_TextRun& r) {
    const ON_Font* f = r.Font();
    return f ? (f->IsBold() ? 1 : 0) | (f->IsItalic() ? 2 : 0) | (f->IsUnderlined() ? 4 : 0) : 0;
  };
  for (int i = 0; i < runs->Count(); ++i) {
    const ON_TextRun* r = (*runs)[i];
    if (!r) continue;
    if (r->Type() == R::kNewline || r->Type() == R::kSoftreturn || r->Type() == R::kParagraph) {
      if (first >= 0) change(base);
      out += '\n', bare += '\n';
      continue;
    }
    if (r->IsStacked() == ON_TextRun::Stacked::kStacked) {
      std::string f = utf8(r->TextString());
      f.erase(0, std::min(f.find_first_not_of(' '), f.size()));
      if (f.find('/') == std::string::npos) return plain;
      out += "[[" + f + "]]", bare += f, mixed = true;
      continue;
    }
    if (r->Type() != R::kText && r->Type() != R::kField) continue;
    const int now = lookOf(*r);
    if (first < 0) first = base = look = now;             // the look of the whole is the style's
    mixed |= now != first;
    const std::string s = utf8(r->TextString());
    change(now);
    out += s, bare += s;
  }
  if (!mixed) return plain;
  change(base);
  auto squeezed = [](std::string s) {
    std::erase_if(s, [](unsigned char c) { return std::isspace(c) || c == '[' || c == ']'; });
    return s;
  };
  if (squeezed(bare) != squeezed(plain)) return plain;    // something in it is not known here: nothing is lost this way
  while (!out.empty() && out.back() == '\n') out.pop_back();
  return out;
}
// Words with <b>, <i> and <u> in them, as Rhino has such text: RTF.
ON_wString marked(const std::string& s, const std::string& font) {
  int look = 0;
  std::string head = "{\\rtf1\\deff0{\\fonttbl{\\f0 " + font + ";}}\\f0 ", out;
  bool any = false;
  std::size_t p = 0;
  int was = 0;
  while (true) {
    const auto e = s.find('\n', p);
    for (auto& b : annotation::bits(s.substr(p, e == std::string::npos ? e : e - p), look)) {
      if (b.look != was) {
        for (auto [bit, t] : {std::pair{1, "\\b"}, std::pair{2, "\\i"}, std::pair{4, "\\ul"}})
          if ((b.look & bit) != (was & bit)) out += std::string(t) + (b.look & bit ? " " : bit == 4 ? "none " : "0 ");
        was = b.look;
      }
      any |= b.look || !b.lower.empty();
      for (char32_t c : draft::decode(b.lower.empty() ? b.text : "[[ " + b.text + "/" + b.lower + "]]"))
        if (c == '\\' || c == '{' || c == '}') out += '\\', out += char(c);
        else if (c < 0x80) out += char(c);
        else if (c < 0x10000) out += "\\u" + std::to_string(int(std::int16_t(c))) + "?";
        else out += '?';
    }
    if (e == std::string::npos) break;
    out += "\\par ", p = e + 1;
  }
  return any ? wide(head + out + "}") : textOut(s);   // the space after [[ : openNURBS drops the first letter there when it writes
}

// An annotation from Rhino's. `parent`: the settings of its style.
std::optional<Annotation> parse(const ON_Geometry& g, const std::string& style, const Settings& parent, const ON_DimStyle& parentStyle, double k, double mm) {
  Annotation a;
  a.style = style;
  if (auto* d = ON_TextDot::Cast(&g)) {
    a.kind = "Dot", a.text = textIn(d->PrimaryText()), a.points = {vec(d->CenterPoint()) * k}, a.style = "Default";
    // Both are sizes on the screen, whatever the zoom.
    if (d->HeightInPoints() > 0 && d->HeightInPoints() != 14) a.overrides["TextHeight"] = num(d->HeightInPoints());
    return a;
  }
  auto* n = ON_Annotation::Cast(&g);
  if (!n) return std::nullopt;
  const ON_Plane& pl = n->Plane();
  const ON_2dVector h = n->HorizontalDirection();
  ON_3dVector x = pl.xaxis * h.x + pl.yaxis * h.y;
  if (!x.Unitize()) x = pl.xaxis;
  a.plane = Plane{vec(pl.origin) * k, vec(x), vec(ON_CrossProduct(pl.zaxis, x))};
  auto on = [&](const ON_2dPoint& p) { return vec(pl.PointAt(p.x, p.y)) * k; };
  // What this one has of its own.
  if (n->HasDimensionStyleOverrides()) {
    const Settings own = tidy(read(n->DimensionStyle(parentStyle), mm)), base = tidy(read(parentStyle, mm));
    for (auto& f : annotation::styleFields()) {
      auto i = own.find(f.key), j = base.find(f.key);
      const std::string v = i == own.end() ? f.standard : i->second, w = j == base.end() ? f.standard : j->second;
      auto p = parent.find(f.key);
      if (v != w && v != (p == parent.end() ? f.standard : p->second)) a.overrides[f.key] = v;
    }
  }
  if (auto* d = ON_Dimension::Cast(n)) {
    a.text = textIn(d->UserText());
    if (a.text.empty()) a.text = "<>";
    a.measureScale = d->DistanceScale() > 0 ? d->DistanceScale() : 1;
    if (!d->UseDefaultTextPoint() && d->TextPoint().IsValid()) a.textAt = on(d->TextPoint());
  } else {
    a.text = formatted(*n, textIn(n->PlainTextWithFields()));
  }
  if (auto* d = ON_DimLinear::Cast(n)) {
    a.points = {on(d->DefPoint1()), on(d->DefPoint2()), on(d->DimlinePoint())};
    if (d->Type() == ON::AnnotationType::Aligned) {
      a.kind = "Aligned";
      return a;
    }
    a.kind = "Linear";
    const double along = std::abs(pl.xaxis * x);
    if ((along > 1e-6 && along < 1 - 1e-9) || std::abs(drafting::measure(a) - std::abs(d->DefPoint2().x) * k * a.measureScale) > 1e-6 * std::max(1.0, k)) {
      a.kind = "Rotated";
      a.points.push_back(a.points[0] + vec(pl.xaxis));
    }
  } else if (auto* d = ON_DimRadial::Cast(n)) {
    a.kind = d->Type() == ON::AnnotationType::Diameter ? "Diameter" : "Radius";
    a.points = {on(d->CenterPoint()), on(d->RadiusPoint()), on(d->DimlinePoint())};
    // "R<>" there is "<>" here, which writes the sign itself.
    const std::string sign = a.kind == "Radius" ? "R" : "\xC3\x98";
    if (auto q = a.text.find(sign + "<>"); q != std::string::npos) a.text.erase(q, sign.size());
  } else if (auto* d = ON_DimAngular::Cast(n)) {
    a.kind = "Angle";
    ON_3dPoint c, p1, p2, a1, a2, dl, tp;
    if (!d->Get3dPoints(&c, &p1, &p2, &a1, &a2, &dl, &tp)) throw std::runtime_error("an angle dimension is damaged");
    auto leg = [&](const ON_3dPoint& p, const ON_2dVector& dir) {
      return p.DistanceTo(c) > 1e-9 * (1 + dl.DistanceTo(c)) ? p : c + pl.xaxis * dir.x + pl.yaxis * dir.y;
    };
    a.points = {vec(c) * k, vec(leg(p1, d->ExtDir1())) * k, vec(leg(p2, d->ExtDir2())) * k, vec(dl) * k};
  } else if (auto* d = ON_DimOrdinate::Cast(n)) {
    a.kind = "Ordinate";
    auto dir = d->GetMeasuredDirection();
    if (dir == ON_DimOrdinate::MeasuredDirection::Unset) dir = d->ImpliedDirection(d->DefPt(), d->LeaderPt());
    Vec3 m = vec(dir == ON_DimOrdinate::MeasuredDirection::Yaxis ? pl.yaxis : pl.xaxis), base = vec(pl.origin) * k;
    a.points = {base, on(d->DefPt()), on(d->LeaderPt()), base + m};
    for (auto& [key, v] : {std::pair{"Kink1", d->KinkOffset1()}, std::pair{"Kink2", d->KinkOffset2()}})
      if (v > 0 && std::isfinite(v) && v < 1e100) {
        auto p = parent.find(key);
        const std::string t = num(v * k);
        if (t != (p == parent.end() ? annotation::styleField(key)->standard : p->second)) a.overrides[key] = t;
      }
  } else if (auto* d = ON_Centermark::Cast(n)) {
    a.kind = "CentreMark";
    a.points = {on(d->CenterPoint()), on(d->CenterPoint() + ON_2dVector(d->Radius(), 0))};
  } else if (auto* d = ON_Leader::Cast(n)) {
    a.kind = "Leader";
    for (unsigned i = 0; i < d->PointCount(); ++i)
      if (ON_3dPoint p; d->Point3d(int(i), p)) a.points.push_back(vec(p) * k);
    if (a.points.size() < 2) throw std::runtime_error("a leader has no line");
  } else if (ON_Text::Cast(n)) {
    a.kind = "Text";
    a.points = {vec(pl.origin) * k};
    if (double t = n->TextRotationRadians(); std::abs(t) > 1e-9) {
      Vec3 X = a.plane.xAxis, Y = a.plane.yAxis;
      a.plane.xAxis = X * std::cos(t) + Y * std::sin(t), a.plane.yAxis = Y * std::cos(t) - X * std::sin(t);
    }
    ON::TextHorizontalAlignment ha;
    ON::TextVerticalAlignment va;
    n->GetAlignment(ha, va);
    auto differ = [&](const char* key, const std::string& v) {
      auto p = parent.find(key);
      if (v != (p == parent.end() ? annotation::styleField(key)->standard : p->second)) a.overrides[key] = v;
      else a.overrides.erase(key);
    };
    differ("HorizontalAlign", find(kAcross, int(ha)));
    differ("VerticalAlign", va <= ON::TextVerticalAlignment::BottomOfTop ? "Top" : va == ON::TextVerticalAlignment::Middle ? "Middle" : "Bottom");
    if (auto* t = n->Text(); t && t->TextIsWrapped() && n->FormattingRectangleWidth() > 0) differ("WrapWidth", num(n->FormattingRectangleWidth() * k));
  } else {
    return std::nullopt;
  }
  return a;
}

json described(const Annotation& a) {
  json j = notejson::annotation(a);
  j.erase("height"), j.erase("value"), j.erase("ties"), j.erase("through");   // numbers of objects mean nothing in the file
  return j;
}

}  // namespace

// ---- writing -------------------------------------------------------------------------------------

struct Writer::Impl {
  ONX_Model& model;
  const Document& doc;
  std::function<int(const std::string&)> hatch;
  std::map<std::string, const ON_DimStyle*> styles;
  std::map<std::string, Settings> parsed;  // each style as it will be read back
  std::map<ObjectId, ON_UUID> ids;

  Impl(ONX_Model& m, const Document& d, std::function<int(const std::string&)> h) : model(m), doc(d), hatch(std::move(h)) {
    bool any = !doc.state().annotationStyles.empty();
    for (auto& [id, o] : doc.state().objects) any |= o->annotation.has_value();
    if (!any) return;
    for (auto& s : annotation::styles(doc)) style(s.name);
    model.m_settings.SetCurrentDimensionStyleId(style(doc.state().annotationStyle)->Id());
  }
  const ON_DimStyle* style(const std::string& name) {
    if (auto it = styles.find(name); it != styles.end()) return it->second;
    const Settings set = annotation::settings(doc, name);
    ON_DimStyle s;
    s.SetName(wide(name == "Default" ? kDefaultName : name).Array());
    s.SetId();  // first: what is set on a style without an id counts as an override
    write(s, set);
    const Settings back = tidy(read(s, 1));
    const json diff = differences(json(back), json(tidy(set)));
    s.SetUserString(kKey, wide(diff.dump()).Array());
    parsed[name] = tidy(set);
    auto ref = model.AddModelComponent(s, true);
    const ON_DimStyle* added = ON_DimStyle::Cast(ref.ModelComponent());
    return styles[name] = added ? added : &ON_DimStyle::Default;
  }
  ON_UUID uuid(ObjectId id) {
    auto [it, fresh] = ids.try_emplace(id);
    if (fresh) ON_CreateUuid(it->second);
    return it->second;
  }
  std::string refText(ObjectId r) {
    std::string s = idText(uuid(refObject(r)));
    if (isSubRef(r)) s += (isFaceRef(r) ? ".f" : ".e") + std::to_string(refEdge(r));
    return s;
  }
  // '#12' in a field becomes "the id of object 12".
  std::string fieldsOut(const std::string& t) {
    return mapFields(t, [&](std::string f) {
      if (auto a = f.find("#"); a != std::string::npos) {
        std::size_t b = a + 1;
        while (b < f.size() && std::isdigit((unsigned char)f[b])) ++b;
        ObjectId id = std::strtoull(f.c_str() + a + 1, nullptr, 10);
        if (b > a + 1 && doc.get(id)) f = f.substr(0, a) + idText(uuid(id)) + f.substr(b);
      }
      std::replace(f.begin(), f.end(), '\'', '"');
      return f;
    });
  }
  ON_Object* note(const Annotation& a, ON_3dmObjectAttributes& attr);
  ON_Object* hatchOf(const Object& o, ON_3dmObjectAttributes& attr);
};

ON_Object* Writer::Impl::note(const Annotation& src, ON_3dmObjectAttributes& attr) {
  Annotation a = src;
  a.text = fieldsOut(a.text);
  json ours = described(a);
  if (!a.refs.empty()) {
    json r = json::array();
    for (auto id : a.refs) r.push_back(refText(id));
    ours["refs"] = r;
  }
  if (!a.ties.empty()) {
    // What its points lie on. Which corner of it is looked up again: Rhino may count them another way.
    std::set<ObjectId> on;
    for (auto& t : a.ties) on.insert(t.object), on.insert(t.other);
    on.erase(kNoObject);
    json r = json::array();
    for (auto id : on) r.push_back(refText(id));
    ours["on"] = r;
  }
  if (a.kind == "Area" || a.kind == "Volume" || a.kind == "CurveLength") {  // Rhino measures these with fields
    std::string f;
    for (auto id : a.refs) f += (f.empty() ? "" : " + ") + ("%<" + a.kind + "(\"" + idText(uuid(refObject(id))) + "\")>%");
    if (f.empty() || a.refs.size() > 1) f = a.display;
    std::string t = a.text;
    if (auto p = t.find("<>"); p != std::string::npos) t.replace(p, 2, f);
    a.text = t;
    a.kind = a.points.size() > 1 ? "Leader" : "Text";
    if (a.kind == "Text") a.overrides["HorizontalAlign"] = "Center";
  }
  // Kinds Rhino has no dimension for: a jogged radius is a radius there, the length of an arc a text.
  if (a.kind == "Jogged") a.kind = "Radius", a.points.resize(3);
  if (a.kind == "ArcLength") {
    const auto box = annotation::textBox(a);
    a.kind = "Text", a.text = a.display, a.points = {(box[0] + box[2]) * 0.5}, a.textAt.reset();
    a.overrides["HorizontalAlign"] = "Center", a.overrides["VerticalAlign"] = "Middle";
  }
  const ON_DimStyle& parent = *style(a.style);
  // Its own settings, as a style that is a child of the one it uses.
  Settings all = annotation::settings(doc, a.style);
  for (auto& [k, v] : a.overrides) all[k] = v;
  ON_DimStyle full(parent);
  write(full, all);
  ON_DimStyle own = parent.CreateOverrideCandidate();
  write(own, all);  // a setter marks what changes as an override
  const bool has = own.HasOverrides();
  auto one = [&](const char* k) { return annotation::number(a, k); };

  const Vec3 n = a.plane.normal(), H = a.plane.xAxis;
  auto& p = a.points;
  ON_Annotation* out = nullptr;
  const ON_UUID id = parent.Id();
  if (a.kind == "Dot") {
    auto* d = new ON_TextDot(P(p.at(0)), textOut(a.text), nullptr);
    d->SetHeightInPoints(std::clamp(int(std::lround(annotation::number(a, "TextHeight"))), 3, 200));
    json back = described(*parse(*d, "Default", {}, ON_DimStyle::Default, 1, 1));
    attr.SetUserString(kKey, wide(differences(back, ours).dump()).Array());
    return d;
  }
  if (a.kind == "Linear" || a.kind == "Aligned" || a.kind == "Rotated") {
    const Vec3 e = p.at(1) - p.at(0);
    Vec3 x = H;
    if (a.kind == "Aligned") {
      x = e - n * e.dot(n);
    } else if (a.kind == "Rotated") {
      x = p.at(3) - p.at(0);
      x = x - n * x.dot(n);
    } else if (double m = drafting::measure(a) / a.measureScale; std::abs(std::abs(e.dot(H)) - m) > std::abs(std::abs(e.dot(a.plane.yAxis)) - m)) {
      x = a.plane.yAxis;
    }
    if (x.length() < 1e-12) return nullptr;
    x = x.normalized();
    auto* d = new ON_DimLinear();
    d->Create(a.kind == "Aligned" ? ON::AnnotationType::Aligned : ON::AnnotationType::Rotated, id, planeOf(p[0], x, n), V(H), P(p[0]), P(p[1]), P(p.at(2)));
    out = d;
  } else if (a.kind == "Radius" || a.kind == "Diameter") {
    auto* d = new ON_DimRadial();
    d->Create(a.kind == "Radius" ? ON::AnnotationType::Radius : ON::AnnotationType::Diameter, id, planeOf(p.at(0), H, n), P(p[0]), P(p.at(1)), P(p.at(2)));
    out = d;
  } else if (a.kind == "Angle") {
    auto* d = new ON_DimAngular();
    d->Create(id, planeOf(p.at(0), H, n), V(H), P(p[0]), P(p.at(1)), P(p.at(2)), P(p.at(3)));
    out = d;
  } else if (a.kind == "Ordinate") {
    Vec3 m = p.size() > 3 ? p[3] - p[0] : H;
    m = (m - n * m.dot(n)).normalized();
    const bool y = std::abs(m.dot(a.plane.yAxis)) > 0.999999;
    const Vec3 x = y ? H : m;  // the usual two directions keep the plane level
    auto dir = y ? ON_DimOrdinate::MeasuredDirection::Yaxis : ON_DimOrdinate::MeasuredDirection::Xaxis;
    auto* d = new ON_DimOrdinate();
    d->Create(id, planeOf(p.at(0), x, n), dir, P(p[0]), P(p.at(1)), P(p.at(2)), one("Kink1"), one("Kink2"));
    d->SetMeasuredDirection(dir);
    out = d;
  } else if (a.kind == "CentreMark") {
    auto* d = new ON_Centermark();
    d->Create(id, planeOf(p.at(0), H, n), P(p[0]), (p.at(1) - p[0]).length());
    out = d;
  } else if (a.kind == "Leader") {
    std::vector<ON_3dPoint> pts;
    for (auto& q : p) pts.push_back(P(q));
    auto* d = new ON_Leader();
    d->Create(marked(a.text, annotation::value(a, "Font")), &parent, int(pts.size()), pts.data(), planeOf(p.at(0), H, n), false, 0);
    out = d;
  } else {
    auto* d = new ON_Text();
    const double wrap = one("WrapWidth");
    d->Create(marked(a.text, annotation::value(a, "Font")), has ? &full : &parent, planeOf(p.at(0), H, n), wrap > 0, wrap, 0);
    d->SetDimensionStyleId(id);
    d->SetAlignment(full.TextHorizontalAlignment(), full.TextVerticalAlignment());
    out = d;
  }
  if (has) out->SetOverrideDimensionStyle(&own, true);
  if (auto* d = ON_Dimension::Cast(out)) {
    auto* dim = const_cast<ON_Dimension*>(d);
    std::string t = a.text;
    if (auto q = t.find("<>"); q != std::string::npos && (a.kind == "Radius" || a.kind == "Diameter")) t.insert(q, a.kind == "Radius" ? "R" : "\xC3\x98");
    dim->SetUserText(textOut(t));
    if (a.measureScale != 1) dim->SetDistanceScale(a.measureScale);
    if (a.textAt) {
      ON_2dPoint q;
      dim->Plane().ClosestPointTo(P(*a.textAt), &q.x, &q.y);
      dim->Set2dTextPoint(q);
      dim->SetUseDefaultTextPoint(false);
    }
    if (auto* angle = ON_DimAngular::Cast(dim)) angle->UpdateDimensionText(&full);
    else dim->UpdateDimensionText(ON::LengthUnitSystem::Millimeters, &full);
  }
  if (auto back = parse(*out, a.style, parsed[a.style], parent, 1, 1)) {
    json file = described(*back);
    attr.SetUserString(kKey, wide(differences(file, ours).dump()).Array());
  }
  return out;
}

ON_Object* Writer::Impl::hatchOf(const Object& o, ON_3dmObjectAttributes& attr) {
  const HatchFill& f = *o.drafting->fill;
  const ON_Plane pl = planeOf(f.plane.origin, f.plane.xAxis, f.plane.normal());
  ON_Xform flat;
  flat.ChangeBasis(ON_Plane::World_xy, pl);
  auto* h = new ON_Hatch();
  h->SetPlane(pl);
  for (TopExp_Explorer e(f.region, TopAbs_FACE); e.More(); e.Next()) {
    const TopoDS_Face face = TopoDS::Face(e.Current());
    const TopoDS_Wire outer = BRepTools::OuterWire(face);
    for (int pass = 0; pass < 2; ++pass)  // the outline first, then the holes in it
      for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next()) {
        const bool out = w.Current().IsSame(outer);
        if (out != (pass == 0)) continue;
        std::unique_ptr<ON_Curve> c(io::on3::shapeToCurve(w.Current()));
        if (!c) continue;
        c->Transform(flat);
        c->ChangeDimension(2);
        h->AddLoop(new ON_HatchLoop(c.release(), out ? ON_HatchLoop::ltOuter : ON_HatchLoop::ltInner));
      }
  }
  if (!h->LoopCount()) {
    delete h;
    return nullptr;
  }
  h->SetPatternIndex(hatch(o.drafting->hatch));
  h->SetPatternRotation(f.angle * kPi / 180);
  h->SetPatternScale(f.scale);
  h->SetBasePoint(ON_2dPoint(0, 0));
  if (f.gradient) {
    const HatchGradient& g = *f.gradient;
    ON_SimpleArray<ON_ColorStop> stops;
    for (auto& [t, c] : g.stops) stops.Append(ON_ColorStop(ON_Color(c.r, c.g, c.b), t));
    h->SetGradientType(g.kind == HatchGradient::Radial ? ON_GradientType::Radial : ON_GradientType::Linear);
    h->SetGradientColors(stops);
    h->SetGradientRepeat(g.repeat > 1 ? (g.reflect ? g.repeat : -g.repeat) : 1);
    h->SetGradientEndPoints(P(g.from), P(g.to));
  }
  if (f.source || f.border || (f.gradient && f.gradient->reflect && f.gradient->repeat <= 1)) {
    json own = json::object();
    if (f.border) own["border"] = true;
    if (f.gradient && f.gradient->reflect) own["reflect"] = true;
    if (f.source) {
      json on = json::array(), seeds = json::array();
      for (auto id : f.source->ids) on.push_back(refText(id));
      for (auto& p : f.source->seeds) seeds.push_back({p.x, p.y, p.z});
      own["on"] = on, own["seeds"] = seeds, own["cells"] = f.source->cells;
    }
    attr.SetUserString(kKey, wide(own.dump()).Array());
  }
  if (f.background) {
    const ON_Color c(f.background->r, f.background->g, f.background->b);
    attr.SetHatchBackgroundFillColor(c, false), attr.SetHatchBackgroundFillColor(c, true);
  }
  return h;
}

Writer::Writer(ONX_Model& model, const Document& doc, std::function<int(const std::string&)> hatch) : p_(new Impl(model, doc, std::move(hatch))) {}
Writer::~Writer() = default;
ON_UUID Writer::uuid(ObjectId id) { return p_->uuid(id); }

ON_Object* Writer::geometry(const Object& o, ON_3dmObjectAttributes& attr, std::vector<ON_Object*>& more) {
  if (hatching::isHatch(o) && o.drafting->fill) return p_->hatchOf(o, attr);
  if (o.drafting && o.drafting->arrows) {
    int d = (o.drafting->arrows->start.empty() ? 0 : int(ON::start_arrowhead)) | (o.drafting->arrows->end.empty() ? 0 : int(ON::end_arrowhead));
    attr.m_object_decoration = ON::ObjectDecoration(d);
  }
  if (!o.annotation) return nullptr;
  if (o.annotation->kind != "Table") return p_->note(*o.annotation, attr);
  // A table is lines and texts to Rhino.
  ON_Object* first = nullptr;
  for (TopExp_Explorer e(o.shape, TopAbs_EDGE); e.More(); e.Next())
    if (ON_Curve* c = io::on3::shapeToCurve(e.Current())) {
      if (first) more.push_back(c);
      else first = c;
    }
  for (auto& r : o.annotation->runs) {
    Annotation t;
    t.kind = "Text", t.text = r.text, t.style = o.annotation->style, t.overrides = o.annotation->overrides;
    t.points = {r.at};
    t.plane = Plane{r.at, r.dir, o.annotation->plane.normal().cross(r.dir)};
    t.overrides["HorizontalAlign"] = r.align < 0 ? "Left" : r.align > 0 ? "Right" : "Center";
    t.overrides["VerticalAlign"] = "Bottom";
    ON_3dmObjectAttributes unused;
    if (ON_Object* g = p_->note(t, unused)) more.push_back(g);
  }
  return first;
}

// ---- reading -------------------------------------------------------------------------------------

struct Reader::Impl {
  const ONX_Model& model;
  Document& doc;
  double mm;
  std::function<std::string(int)> hatch;
  bool freshStyles;  // nothing here is annotated yet: the file's current style can be taken over
  struct Style {
    const ON_DimStyle* theirs = nullptr;
    std::string name;
    Settings set;
  };
  std::map<ON_UUID, Style, decltype([](const ON_UUID& a, const ON_UUID& b) { return ON_UuidCompare(a, b) < 0; })> styles;
  std::map<std::string, ObjectId> ids;
  std::vector<std::pair<ObjectId, std::vector<std::string>>> refs;  // what areas and lengths measure
  std::vector<std::pair<ObjectId, std::vector<std::string>>> on;    // what the points of dimensions lie on
  std::vector<std::pair<ObjectId, std::pair<std::vector<std::string>, HatchSource>>> sources;  // what hatches follow
  std::vector<ObjectId> notes;
  std::vector<std::string> pending, pendingOn;
  std::optional<HatchSource> pendingSource;

  Impl(const ONX_Model& m, Document& d, double k, std::function<std::string(int)> h) : model(m), doc(d), mm(k), hatch(std::move(h)) {
    freshStyles = doc.state().annotationStyles.empty();
    for (auto& [id, o] : doc.state().objects) freshStyles &= !o->annotation;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::DimStyle);
    for (auto* c = it.FirstComponent(); c; c = it.NextComponent())
      if (auto* s = ON_DimStyle::Cast(c))
        if (ON_wString own; s->GetUserString(kKey, own)) use(*s);  // Akriti's own styles come along, used or not
  }
  const Style& use(const ON_DimStyle& s) {
    auto& e = styles[s.Id()];
    if (e.theirs) return e;
    e.theirs = &s;
    json j(tidy(read(s, mm)));
    ON_wString own;
    if (s.GetUserString(kKey, own)) applyDifferences(j, utf8(own));
    e.set = tidy(j.get<Settings>());
    std::string name = utf8(s.Name());
    if (name.empty()) name = "Imported";
    if (name == kDefaultName || name == "Shilpi Default" || name == "Akriti Default") name = "Default";   // the last two: files from before the renames
    // The same style is there already, or the name is taken by another.
    bool taken = false;
    for (auto& have : annotation::styles(doc))
      if (have.name == name) {
        if (tidy(have.set) == e.set) {
          e.name = name;
          return e;
        }
        taken = !(freshStyles && name == "Default" && !annotation::find(doc, name));
      }
    e.name = taken ? annotation::freeName(doc, name) : name;
    annotation::put(doc, AnnotationStyle{e.name, e.set});
    return e;
  }
  const Style& styleOf(const ON_UUID& id) {
    if (auto it = styles.find(id); it != styles.end()) return it->second;
    if (auto* s = ON_DimStyle::Cast(model.ComponentFromId(ON_ModelComponent::Type::DimStyle, id).ModelComponent())) return use(*s);
    const ON_DimStyle& s = ON_DimStyle::SystemDimstyleFromId(id);
    return use(ON_UuidIsNil(s.Id()) ? ON_DimStyle::Default : s);
  }
};

Reader::Reader(const ONX_Model& model, Document& doc, double mm, std::function<std::string(int)> hatch) : p_(new Impl(model, doc, mm, std::move(hatch))) {}
Reader::~Reader() = default;

bool Reader::object(const ON_Geometry& g, const ON_3dmObjectAttributes* attr, double k, Object& o) {
  p_->pending.clear(), p_->pendingOn.clear(), p_->pendingSource.reset();
  if (auto* h = ON_Hatch::Cast(&g)) {
    std::vector<TopoDS_Shape> curves;
    for (int i = 0; i < h->LoopCount(); ++i) {
      std::unique_ptr<ON_Curve> c(h->LoopCurve3d(i));
      if (c) curves.push_back(io::on3::curveToShape(*c, k));
    }
    auto faces = hatching::region(curves);
    if (faces.empty()) throw std::runtime_error("a hatch has no closed outline");
    std::string pattern = p_->hatch(h->PatternIndex());
    std::optional<Color> back;
    auto color = [](const ON_Color& c) { return Color{std::uint8_t(c.Red()), std::uint8_t(c.Green()), std::uint8_t(c.Blue())}; };
    if (h->GetGradientType() != ON_GradientType::None) pattern = "Solid";
    if (attr)
      if (ON_Color c = attr->HatchBackgroundFillColor(); c != ON_Color::UnsetColor && c.Alpha() != 255) back = color(c);
    const ON_Plane& pl = h->Plane();
    Plane at{vec(h->BasePoint()) * k, vec(pl.xaxis), vec(pl.yaxis)};
    o = hatching::make(p_->doc, hatching::joined(faces), pattern.empty() ? "Hatch1" : pattern, h->PatternScale() > 0 ? h->PatternScale() : 1,
                       h->PatternRotation() * 180 / kPi, at.origin, at, back);
    HatchFill& f = *o.drafting->fill;
    if (const auto t = h->GetGradientType(); t == ON_GradientType::Linear || t == ON_GradientType::Radial) {
      ON_SimpleArray<ON_ColorStop> stops;
      h->GetGradientColors(stops);
      HatchGradient g;
      g.kind = t == ON_GradientType::Radial ? HatchGradient::Radial : HatchGradient::Linear;
      for (int i = 0; i < stops.Count(); ++i) g.stops.push_back({std::clamp(stops[i].m_position, 0.0, 1.0), color(stops[i].m_color)});
      std::stable_sort(g.stops.begin(), g.stops.end(), [](auto& x, auto& y) { return x.first < y.first; });
      const double n = h->GetGradientRepeat();
      if (std::abs(n) > 1) g.repeat = std::abs(n), g.reflect = n > 0;
      ON_3dPoint from, to;
      h->GetGradientEndPoints(from, to);
      if (from.IsValid() && to.IsValid()) g.from = vec(from) * k, g.to = vec(to) * k;
      if (g.stops.size() == 1) o.color = g.stops[0].second;
      if (g.stops.size() > 1 && (g.to - g.from).length() > 1e-9) f.gradient = g;
    }
    ON_wString own;
    if (attr && attr->GetUserString(kKey, own) && !std::getenv("AKRITI_3DM_PLAIN"))
      if (json j = json::parse(utf8(own), nullptr, false); j.is_object()) {
        try {
          if (j.value("border", false)) f.border = true, hatching::rebuild(p_->doc, o);
          if (f.gradient && j.value("reflect", false)) f.gradient->reflect = true;
          if (j.contains("on")) {
            HatchSource s;
            s.cells = j.value("cells", false);
            for (auto& q : j.value("seeds", json::array())) s.seeds.push_back(Vec3{q.at(0).get<double>(), q.at(1).get<double>(), q.at(2).get<double>()} * k);
            p_->pendingOn = j["on"].get<std::vector<std::string>>(), p_->pendingSource = s;
          }
        } catch (const json::exception&) {  // written by hand, or by something newer
        }
      }
    return true;
  }
  auto* n = ON_Annotation::Cast(&g);
  if (!n && !ON_TextDot::Cast(&g)) return false;
  static const ON_DimStyle none;
  const Impl::Style* s = n ? &p_->styleOf(n->DimensionStyleId()) : nullptr;
  auto a = parse(g, s ? s->name : "Default", s ? s->set : Settings{}, s ? *s->theirs : none, k, p_->mm);
  if (!a) return false;
  json j = described(*a);
  ON_wString own;
  if (attr && attr->GetUserString(kKey, own)) {
    applyDifferences(j, utf8(own));
    if (auto r = j.find("refs"); r != j.end()) {
      for (auto& x : *r)
        if (x.is_string()) p_->pending.push_back(x.get<std::string>());
      j.erase(r);
    }
    if (auto r = j.find("on"); r != j.end()) {
      for (auto& x : *r)
        if (x.is_string()) p_->pendingOn.push_back(x.get<std::string>());
      j.erase(r);
    }
  }
  Annotation note = notejson::annotation(j);
  annotation::resolve(p_->doc, note);
  o.shape = drafting::build(note);
  o.annotation = note;
  return true;
}

void Reader::added(const ON_3dmObjectAttributes* a, ObjectId id) {
  if (a) p_->ids[idText(a->m_uuid)] = id;
  auto o = p_->doc.get(id);
  if (o && o->annotation) p_->notes.push_back(id);
  if (!p_->pending.empty()) p_->refs.push_back({id, p_->pending}), p_->pending.clear();
  if (p_->pendingSource) p_->sources.push_back({id, {p_->pendingOn, *p_->pendingSource}});
  else if (!p_->pendingOn.empty()) p_->on.push_back({id, p_->pendingOn});
  p_->pendingOn.clear(), p_->pendingSource.reset();
}

void Reader::finish() {
  auto lower = [](std::string s) {
    for (auto& c : s) c = char(std::tolower((unsigned char)c));
    return s;
  };
  std::map<std::string, ObjectId> ids;
  for (auto& [u, id] : p_->ids) ids[lower(u)] = id;
  auto found = [&](const std::string& t) -> ObjectId {  // "id" or "id.e3"
    auto it = ids.find(lower(t.substr(0, 36)));
    if (it == ids.end()) return kNoObject;
    if (t.size() < 39) return it->second;
    const int n = std::atoi(t.c_str() + 38);
    return t[37] == 'f' ? faceRef(it->second, n) : edgeRef(it->second, n);
  };
  auto put = [&](ObjectId id, const std::function<bool(Annotation&)>& f) {
    Object o = *p_->doc.get(id);
    if (!f(*o.annotation)) return;
    annotation::resolve(p_->doc, *o.annotation);
    o.shape = drafting::build(*o.annotation);
    p_->doc.replace(id, o);
  };
  for (auto& [id, r] : p_->refs)
    put(id, [&](Annotation& a) {
      for (auto& t : r)
        if (auto x = found(t); x != kNoObject) a.refs.push_back(x);
      return true;
    });
  for (auto id : p_->notes)
    put(id, [&](Annotation& a) {
      if (!annotation::hasFields(a.text)) return false;
      a.text = mapFields(a.text, [&](std::string f) {
        for (std::size_t i = 0; i + 36 <= f.size(); ++i)
          if (f[i + 8] == '-' && f[i + 13] == '-' && f[i + 18] == '-' && f[i + 23] == '-')
            if (auto x = found(f.substr(i, 36)); x != kNoObject) {
              f = f.substr(0, i) + "#" + std::to_string(x) + f.substr(i + 36);
              break;
            }
        std::replace(f.begin(), f.end(), '"', '\'');
        return f;
      });
      return true;
    });
  for (auto& [id, names] : p_->on) {
    std::vector<ObjectId> on;
    for (auto& t : names)
      if (auto x = found(t); x != kNoObject) on.push_back(x);
    auto o = p_->doc.get(id);
    if (on.empty() || !o || !o->annotation) continue;
    Object n = *o;
    if (o->space != 0) n.annotation->styled["OnPage"] = std::to_string(o->space);
    if (annotation::tie(p_->doc, *n.annotation, on)) p_->doc.replace(id, n);
  }
  for (auto& [id, s] : p_->sources) {
    HatchSource src = s.second;
    for (auto& t : s.first)
      if (auto x = found(t); x != kNoObject) src.ids.push_back(x);
    auto o = p_->doc.get(id);
    if (src.ids.size() != s.first.size() || src.ids.empty() || src.seeds.empty() || !o || !hatching::isHatch(*o) || !o->drafting->fill) continue;
    Object n = *o;
    n.drafting->fill->source = src;
    p_->doc.replace(id, n);
  }
  // The style new dimensions get, when nothing here had one.
  if (p_->freshStyles)
    if (auto it = p_->styles.find(p_->model.m_settings.CurrentDimensionStyleId()); it != p_->styles.end()) annotation::setCurrent(p_->doc, it->second.name);
}

}  // namespace ak::notes3dm
#endif
