// Akriti core: engineering sheet templates - a border and a title block for any paper size.
//
// A template is a small JSON file (.shtemplate, see docs/SHEET_TEMPLATES.md). The same template
// goes onto a 3D or BIM layout and onto a 2D sheet, and its words are asked for once. A few
// plain ones are built in; a firm's own is a file put in a templates folder.
#pragma once

#include <akriti/document.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ak::draft {
class MemDb;
}

namespace ak::sheets::templates {

using Point = std::array<double, 2>;

struct Element {
  enum class Kind { Line, Rect, Text, Field, Fill } kind = Kind::Line;
  // Where its numbers are measured from: the title block's lower left corner, the lower left
  // corner inside the margins, or (in a strip) down from the top of the strip.
  enum class From { Block, Left, Top } from = From::Block;
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // Line, Rect. Text and Field: at x0, y0 (the baseline)
  double width = 0.18;                     // pen, mm
  std::string text;                        // Text: the words. Field: its name
  std::string value;                       // Field: what it says until it is filled in
  double height = 2.5;                     // of capitals, mm
  bool bold = false;
  int align = -1;                          // -1 left, 0 centre, 1 right
  std::uint32_t color = 0;                 // 0xRRGGBB
  std::vector<std::vector<Point>> loops;   // Fill: outlines, holes inside (even-odd)
};

struct Template {
  std::string name, about;
  double width = 180, height = 40;         // the title block, mm
  double margin = 10;
  enum class Frame { None, Around, Above } frame = Frame::Around;
  bool strip = false;                      // a strip down the right side, not a box in the corner
  std::string font = "Arial";              // of its words
  std::vector<Element> elements;
};

Template parse(const std::string& json);   // throws std::runtime_error saying what is wrong
// .shtemplate files are read from share/design-studio/templates beside the program, from the templates folder
// among the user's settings, and from folders added here. A file replaces a built-in of the same name.
void addFolder(const std::string& folder);
std::vector<Template> all();
Template find(const std::string& name);    // throws when there is none
// The names of a template's fields, in the order they appear.
std::vector<std::string> fields(const Template& t);

// A template laid out on a sheet, everything in mm from the sheet's lower left corner.
struct Placed {
  double width = 420, height = 297;
  std::vector<Element> elements;           // From::Block throughout, in sheet mm
  double left = 0, bottom = 0, right = 0, top = 0;   // the space left for the drawing
};
// margin < 0: the template's own.
Placed place(const Template& t, double width, double height, double margin = -1);

// Put it on a layout page: objects in one group, words that read the page's text fields.
std::vector<ObjectId> apply(Document& doc, LayoutId page, const Template& t, double margin = -1);
// A new page of this size with it on, and a detail filling the space left when `view` names one.
LayoutId newPage(Document& doc, const Template& t, double width, double height, const std::string& name,
                 const std::string& view = "Top", double margin = -1);
// The 2D side: a new sheet with the title block as a block with attributes, and a viewport.
std::string newSheet(draft::MemDb& db, const Template& t, double width, double height, const std::string& name, double margin = -1,
                     bool viewport = true, const std::map<std::string, std::string>& words = {});

}  // namespace ak::sheets::templates
