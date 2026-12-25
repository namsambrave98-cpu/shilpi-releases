// Akriti core: annotation styles, and what dimensions and text look like.
//
// A style is a short list of settings that differ from the standard ones. Every setting is
// described once, in styleFields(), and the style window, the overrides of one dimension,
// files and MatchAnnotation all go by that list.
#pragma once

#include <akriti/document.hpp>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace ak::annotation {

struct StyleField {
  enum Kind { Toggle, List, Number, Text, Font, Colour };
  std::string key, group, label;
  Kind kind = Text;
  std::string standard;                  // the value when nothing is set; Yes/No for toggles
  std::vector<std::string> choices;      // for List
};
std::string kindName(const std::string& kind);  // "linear dimension", "text"
const std::vector<StyleField>& styleFields();
const StyleField* styleField(const std::string& key);  // any case; null when there is none
// The value brought into the field's own form; throws std::runtime_error when it doesn't fit.
std::string checked(const StyleField& f, const std::string& value);

// ---- styles in a document
std::vector<AnnotationStyle> styles(const Document& doc);         // at least "Default"
const AnnotationStyle* find(const Document& doc, const std::string& name);  // null when not the document's own
std::map<std::string, std::string> settings(const Document& doc, const std::string& name);
// Add a style or change the one of that name; everything drawn with it follows.
void put(Document& doc, const AnnotationStyle& style);
void rename(Document& doc, const std::string& from, const std::string& to);
void remove(Document& doc, const std::string& name, const std::string& instead = "Default");
void setCurrent(Document& doc, const std::string& name);
std::string freeName(const Document& doc, const std::string& base);
// Ready-made ones: millimetres and feet-inches at usual drawing scales.
const std::vector<AnnotationStyle>& starters();

// ---- one annotation
using Settings = std::map<std::string, std::string>;
std::string value(const Annotation& a, const std::string& key);    // override, then style, then standard
double number(const Annotation& a, const std::string& key);
bool on(const Annotation& a, const std::string& key);
// Set an override; empty takes it off again.
void override_(Annotation& a, const std::string& key, const std::string& value);
// Take the style, the measured objects and the fields from the document. drafting::build comes after it.
void resolve(const Document& doc, Annotation& a);
// Bring every annotation that measures or names one of `changed` up to date (all of them when empty).
int refresh(Document& doc, const std::set<ObjectId>& changed = {});
bool refreshOne(Document& doc, ObjectId id);   // true when it said something else
bool hasFields(const std::string& text);
// The fields to choose from in a window: what each is, its code ("@" stands for an object) and its group.
struct Field {
  std::string name, code, group;
};
const std::vector<Field>& fieldList();
std::string fieldCode(const Field& f, ObjectId object = kNoObject);   // "%<Area(\"#12\")>%"

// ---- following what they were placed on
// New dimensions are tied to the objects their points lie on while this is on.
bool tying();
void setTying(bool on);
// Tie the points of a dimension to what lies there: to one of `on` when given, else to anything seen.
bool tie(const Document& doc, Annotation& a, const std::vector<ObjectId>& on = {});
// Every object it measures, names in a field, is tied to or reads through.
std::set<ObjectId> measured(const Annotation& a);
// Give the objects it measures other numbers. `elsewhere`: it is in another document now, and what
// `to` does not know (kNoObject) is not there: those words stay as they are.
void renumber(Annotation& a, const std::function<ObjectId(ObjectId)>& to, bool elsewhere = false);
// Bring dimensions and hatches along with what changed since `before`. Document calls it by itself.
void follow(Document& doc, const Document::State& before);
// The points to drag a note by: its own, then the middle of its text, or for plain text its right-hand end.
std::vector<Vec3> grips(const Annotation& a);
void moveGrip(Annotation& a, int i, const Vec3& to);   // annotation::resolve and drafting::build come after
// The same for an object: a note or a hatch (empty for anything else). `f` says where the picked points go.
std::vector<Vec3> grips(const Object& o);
void moveGrips(const Document& doc, Object& o, const std::set<int>& picked, const std::function<Vec3(const Vec3&)>& f);
// The settings a note has of its own become its style's, for everything drawn with it; or a new style.
void intoStyle(Document& doc, ObjectId note, const std::string& newName = "");
// Words in a block that each use fills in for itself: %<BlockAttributeText("key","prompt","default")>%,
// or %<UserText("block","key","prompt","default")>%. The use keeps them in its user text.
struct Attribute {
  std::string key, prompt, standard;
};
std::vector<Attribute> attributes(const std::string& text);
// Those fields replaced by what `words` holds, or by their defaults. False when there are none.
bool fillAttributes(std::string& text, const std::map<std::string, std::string>& words);
// The name of the open file, for the FileName field.
void setFileName(const std::string& path);

// ---- figures
// "1250", "4'-1 1/4\"", "1.25 m" ... in the annotation's units. `alternate`: in its second units.
std::string formatLength(const Annotation& a, double length, bool alternate = false);  // length in the file's unit
std::string formatAngle(const Annotation& a, double degrees);
std::string formatArea(const Annotation& a, double area);
std::string formatVolume(const Annotation& a, double volume);
// Millimetres in one unit of the file the annotation is in.
double modelMm(const Annotation& a);
// The same for sizes such as text height: 1 on a page, where the unit is paper millimetres.
double sizeMm(const Annotation& a);
// The nearest fraction: 5.25 with 1/16 steps is "5 1/4".
std::string fraction(double v, int denominator, bool showZeroWhole = false);

// ---- drawing
// Letters of every run as pen strokes (single-line fonts) and four-sided pieces (TrueType).
struct Letters {
  std::vector<std::vector<Vec3>> strokes;
  std::vector<std::array<Vec3, 4>> fills;
};
// detail 0 (tiny) to 2 (large). `only`: one run.
Letters letters(const Annotation& a, int detail = 1, int only = -1);
// The font file its letters come from. `lean`: they are slanted by hand, as there is no italic one.
std::string fontFile(const Annotation& a, bool& lean);
double textWidth(const Annotation& a, const std::string& s, int look = 0);  // at height 1; `look` as TextRun::look
// The plain fonts a PDF has by itself (Arial and its look-alikes, not bold or italic).
bool plainFont(const Annotation& a);
// The letters as they are to be drawn when its plane is seen from behind, or for a view whose directions to
// the right and up are given; empty when they stay as they are.
std::optional<Annotation> turnedOver(const Annotation& a, bool upsideDown = false);   // about its upright axis, or its level one
std::optional<Annotation> facing(const Annotation& a, const Vec3& right, const Vec3& up);
// The four corners of the text, for picking, masks and moving it.
std::array<Vec3, 4> textBox(const Annotation& a);
// Letters as closed curves (or centre lines for single-line fonts): TextObject and Explode.
TopoDS_Shape outlines(const Annotation& a, bool faces);

// ---- arrowheads
const std::vector<std::string>& arrowNames();
// An arrowhead at `tip` pointing along `dir`: filled outlines and lines. Returns how far back
// the dimension line should stop.
double arrow(const std::string& name, const Vec3& tip, const Vec3& dir, const Vec3& normal, double size,
             std::vector<std::vector<Vec3>>& fills, std::vector<std::vector<Vec3>>& lines);

}  // namespace ak::annotation
