// Akriti core: drawing sheets for the Draft persona.
//
// A sheet is a paper size with a border, a title block and views of the model
// (Top, Front, Right, Iso ...) at a drawing scale. Views are worked out from the
// model each time the sheet is drawn, so a sheet never goes stale. Sheets are
// kept in the document (note "akriti.sheets") and the title block fields in
// notes "akriti.title.<Field>", so both save, open and undo with the model.
#pragma once

#include <akriti/document.hpp>
#include <akriti/layouts.hpp>
#include <akriti/types.hpp>

#include <string>
#include <vector>

namespace ak::sheets {

struct SheetView {
  std::string direction = "Top";    // Top, Bottom, Front, Back, Right, Left, Iso
  double scale = 10;                // drawing scale 1:scale
  double x = 0, y = 0;              // centre of the view on the paper, mm from the lower left
  Vec3 modelCentre;                 // model point drawn at (x, y)
  std::vector<ObjectId> objects;    // empty = every visible object
  bool hiddenLines = true;          // show hidden edges dashed
  std::string label;                // caption under the view, e.g. "FRONT VIEW"
};

struct Sheet {
  std::string name = "Sheet 1";
  std::string paper = "A3";         // A4, A3, A2, A1, A0
  bool landscape = true;
  std::string projection = "First"; // First (ISO E, India, Europe) or Third (ISO A, US)
  std::vector<SheetView> views;
};

// Paper width and height in mm.
void paperSize(const std::string& paper, bool landscape, double& w, double& h);
std::vector<std::string> paperNames();

// The title block fields, in order, and their stored values.
std::vector<std::string> titleFields();
std::string titleValue(const Document& doc, const std::string& field);
void setTitleValue(Document& doc, const std::string& field, const std::string& value);

std::string dateToday();   // as title blocks write it, 31-12-2026

std::vector<Sheet> load(const Document& doc);
void save(Document& doc, const std::vector<Sheet>& sheets);

// Fill a sheet with views of `objects` (empty = all visible): "Standard" puts
// Front, Top and a side view in projection with an Iso view in the free corner;
// any single direction makes one large view. Chooses a standard scale that fits.
void layout(Sheet& sheet, const Document& doc, const std::vector<ObjectId>& objects, const std::string& views = "Standard");

// What a sheet looks like on paper, in mm from the lower-left corner.
struct Line2 {
  double x0, y0, x1, y1;
  double weight = 0.25;             // pen width, mm
  bool dashed = false;
  Color color{0, 0, 0};
};
struct Text2 {
  double x, y;                      // anchor on the baseline
  double height = 2.5;
  double angleDeg = 0;
  std::string text;                 // UTF-8
  int align = 0;                    // 0 left, 1 centre, 2 right
  bool bold = false;
};
struct Drawing {
  double width = 420, height = 297;
  std::vector<Line2> lines;
  std::vector<Text2> texts;
};
Drawing draw(const Document& doc, const Sheet& sheet, int sheetNumber = 1, int sheetCount = 1);

// The unit of the model as it is written on a sheet: "MM", "INCHES".
std::string unitWords(const Document& doc);
// Sizes that sheets keep of the model, times `f`: called when the file's unit changes.
void scaleModel(Document& doc, double f);
// Sheets as pages to print, beside those of layouts.
std::vector<layouts::Page> pages(const Document& doc, const std::vector<Sheet>& sheets);
// Write sheets as a vector PDF, one page per sheet. Throws on failure.
void exportPdf(const Document& doc, const std::vector<Sheet>& sheets, const std::string& path);
// A PDF of the model's Top view on one A3 sheet, for documents with no sheets.
void exportPdfQuick(const Document& doc, const std::string& path);

// Approximate width of text in the standard Helvetica font, mm.
double textWidth(const std::string& utf8, double height);

}  // namespace ak::sheets
