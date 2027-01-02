// Akriti drafting: dimensions and leaders are the ones of the 3D side.
//
// A dimension style of a drawing and an annotation style of the model hold the same settings
// (see annotation::styleFields). DimStyleDef keeps those a DWG has a place for the way a DWG
// writes them, and the rest in DimStyleDef::more; the functions here read and set them under
// the names both sides use. drafting::draw makes the lines and letters for both.
#pragma once

#include <akriti/draft/db.hpp>

#include <map>
#include <optional>
#include <string>

namespace ak { struct Annotation; }

namespace ak::draft {

using Settings = std::map<std::string, std::string>;

// Millimetres in one unit of the drawing (1 when it says none).
double drawingMm(const Tables& t);
// How many times larger something measured in `from` is when it is written in `to` ("Inches" in "Millimeters": 25.4). 1 when either has no unit.
double unitsApart(const std::string& from, const std::string& to);

// Every setting of a style that differs from the standard one. `paper`: for something on a sheet.
Settings dimSettings(const DimStyleDef& d, const Tables& t, bool paper = false);
// One setting by its name; throws std::runtime_error when the value doesn't fit. May add a text style for a font.
void setDimSetting(Tables& t, DimStyleDef& d, const std::string& key, const std::string& value, bool paper = false);
// A style from settings, on top of the standard one.
DimStyleDef dimStyleFrom(Tables& t, const std::string& name, const Settings& set);
// The value of a setting for one dimension: its own, then its style's, then the standard one.
std::string dimValue(const Entity& e, const Tables& t, const std::string& key);
double dimNumber(const Entity& e, const Tables& t, const std::string& key);
// Give one dimension a setting of its own; an empty value takes it back to the style.
void setOwn(Entity& e, const Tables& t, const std::string& key, const std::string& value);

// The annotation a dimension or leader is. Its points are in drawing units, on the XY plane.
Annotation noteOf(const Entity& e, const Tables& t);
// The dimension or leader an annotation is: none for texts and what a drawing has no kind for,
// or when it does not lie flat. `mm`: model units in one drawing unit.
std::optional<Entity> entityOfNote(const Annotation& a, double mm);

// ---- DWG: the settings by their numbers there (DIMTXT is 140 ...)
using Codes = std::map<int, std::string>;
Codes dimCodes(const DimStyleDef& d, const Tables& t);
void applyCodes(Tables& t, DimStyleDef& d, const Codes& c);
std::string writeCodes(const Codes& c);              // "40=50;140=2.5"
Codes readCodes(const std::string& s);
// Settings a DWG has no number for, kept as words beside it.
Settings dwgCannot(const Settings& s);
std::string writeSettings(const Settings& s);
Settings readSettings(const std::string& s);
// What a dimension has of its own, as numbers, and back.
Codes ownCodes(const Entity& e, const Tables& t);
void ownFromCodes(Entity& e, const Tables& t, const Codes& c);

}  // namespace ak::draft
