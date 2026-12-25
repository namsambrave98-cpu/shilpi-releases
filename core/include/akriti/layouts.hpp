// Akriti core: layouts (pages to print) and the details on them.
//
// A page is measured in mm from its lower left corner. A detail is an object on the page
// whose shape is its frame, a rectangle, and whose DetailView says how the model is seen
// inside it. A parallel detail has a scale: `scale` mm of model for one mm of paper.
//
// draw() works out everything on a page as pens, fills, texts and pictures in mm; the PDF
// is written from that, so what measures 10 mm in the drawing measures 10 mm on paper.
#pragma once

#include <akriti/document.hpp>

#include <array>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ak::layouts {

// ---- pages ---------------------------------------------------------------------------------
struct PageSize {
  std::string name;
  double width, height;      // portrait, mm
};
const std::vector<PageSize>& pageSizes();        // A4 .. A0, Letter ... Arch E
std::string pageSizeName(double w, double h);    // "A3", or "" for a size of its own

struct NewLayout {
  std::string name;          // empty = "Page 1", "Page 2" ...
  double width = 420, height = 297;
  int details = 1;           // 0 to 4
  bool thirdAngle = false;   // where the views go when there are four
};
LayoutId create(Document& doc, const NewLayout& what);
// Everything on the page comes along. Returns the new page.
LayoutId copy(Document& doc, LayoutId id, const std::string& name = "");
void remove(Document& doc, LayoutId id);
void rename(Document& doc, LayoutId id, const std::string& name);
void move(Document& doc, LayoutId id, int places);   // up (< 0) or down the list
// Several together: they keep their order, and stop where the first of them meets the end of the list.
void move(Document& doc, const std::set<LayoutId>& ids, int places);
// Size and margins; throws when the size cannot be printed.
void resize(Document& doc, LayoutId id, double width, double height);
void checkSize(double width, double height);
// The page's own words (title, drawing number, revision ...). An empty value takes the word away.
void setUserText(Document& doc, const std::vector<LayoutId>& ids, const std::map<std::string, std::string>& words);
// What a title block says for one of them: the page's own word, else the file's of that name (Document text, or
// the title block of the drawing sheets). "Scale" is worked out from the details and "Title" is the page's
// name while nobody says otherwise. A dash = nothing said yet.
std::string userWord(const Document& doc, LayoutId id, const std::string& key);
// What the text field LayoutUserText("key") says in a text on a page; nothing for any other field.
std::optional<std::string> userField(const Document& doc, const Annotation& a, const std::string& code);
// Texts on pages that say the page's name, number, size or words, worked out again, each for its own page.
// Everything here that changes the list of pages calls it; so does whoever changes the title block's fields.
void refreshTexts(Document& doc);
// Those words of every page as a table, "Layout,Key,Value" on each line, and read back by page name.
std::string userTextCsv(const Document& doc);
int readUserTextCsv(Document& doc, const std::string& csv);
const Layout* byName(const Document& doc, const std::string& name);  // by name, or by number from 1
std::string freeName(const Document& doc, const std::string& base = "");
// Bring pages with what is on them from another document. Layers are matched by path; blocks,
// linetypes, hatch patterns, materials and text styles they use come along, and details keep their
// scale when the two files have different units.
int importFrom(Document& doc, const Document& other, const std::vector<LayoutId>& which);

std::vector<ObjectPtr> objectsOn(const Document& doc, LayoutId id);
std::vector<ObjectPtr> detailsOn(const Document& doc, LayoutId id);

// ---- details --------------------------------------------------------------------------------
struct Rect {
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  double width() const { return x1 - x0; }
  double height() const { return y1 - y0; }
  double cx() const { return (x0 + x1) / 2; }
  double cy() const { return (y0 + y1) / 2; }
  bool contains(double x, double y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
};
Rect frameOf(const Object& detail);
TopoDS_Shape frameShape(const Rect& r);
bool upright(const Object& detail);         // its frame has not been turned: details print in upright frames only

// A border just inside the margins and a title block in its lower right corner, made of ordinary lines
// and texts in one group. Its texts are fields: the page's own words first, else the file's. Returns what it made.
std::vector<ObjectId> addTitleBlock(Document& doc, LayoutId id);

// The view's axes: where it looks, right and up on the page.
struct Axes {
  Vec3 dir, right, up;
};
Axes axesOf(const DetailView& d);
// Top, Front ... or Perspective or Isometric.
void setView(DetailView& d, const std::string& kind);
// Any direction, with `up` upright on the page.
void setDirection(DetailView& d, const Vec3& dir, const Vec3& up, bool parallel);
// Centre on what is visible in the detail at the largest usual scale that fits.
void fit(const Document& doc, DetailView& d, double w, double h);
double niceScale(double atLeast);            // 1, 2, 2.5, 5, 10 ... and 1/2, 1/5 for enlargements
// Scales to pick from: what they are called, and mm of model for one mm of paper.
struct UsualScale {
  std::string name;                          // 1:50, or 1/4" = 1'-0"
  double ratio;
};
const std::vector<UsualScale>& metricScales();
const std::vector<UsualScale>& imperialScales();
// "1:50", "2:1", "50" or 1/4"=1'-0" (also 1/4=1' and 1"=20') as mm of model for one mm of paper; 0 = not a scale.
double readScale(const std::string& text);
std::string scaleText(const DetailView& d, double unitMm = 1);  // "1:10", "2:1", "NTS" for perspectives; unitMm: mm in one unit of the file

// Page point to model point on the plane through the target, and back. Parallel details
// are exact; perspective ones follow the line of sight. False when behind the eye.
Vec3 toModel(const Object& detail, double x, double y);
bool toPage(const Object& detail, const Vec3& p, double& x, double& y);
// The detail under a page point: the last made on top.
ObjectPtr detailAt(const Document& doc, LayoutId id, double x, double y);

// A new detail on the page: layers whose "New detail on" is off start off in it.
ObjectId addDetail(Document& doc, LayoutId id, const Rect& frame, const std::string& kind = "Top", double scale = 0);
// A new detail beside a parallel one, showing the view that belongs on that side of it, at the same
// scale and in line with it. `at`: a point on the page on the side where it goes.
ObjectId addProjectedDetail(Document& doc, ObjectId from, double x, double y, bool thirdAngle);
// A new detail in the middle of a page that shows what a model view shows, `width` by `height` of the model
// at the target, at the nearest usual scale that fits.
ObjectId addViewDetail(Document& doc, LayoutId id, DetailView view, double width, double height);
// The same view in a detail that is there already. Throws when it is locked.
void setDetailView(Document& doc, ObjectId id, DetailView view, double width, double height);
// Change a detail's view as one undo step. Dimensions on the page that measure through it stay on the
// model and go on reading its lengths.
void editDetail(Document& doc, ObjectId id, const std::string& label, const std::function<void(DetailView&)>& f);

// ---- printing --------------------------------------------------------------------------------
enum class ColorMode { Print, Display, Grayscale, Black };
struct PrintOptions {
  ColorMode color = ColorMode::Print;
  double widthScale = 1;             // times every width but hairlines
  std::optional<double> defaultWidth;  // empty = the document's
  bool vector = true;                // false: every detail as a picture
  double dpi = 300;                  // for pictures: shaded and rendered details
  bool linetypes = true;
  bool lockedObjects = true;
  bool onlySelected = false;
  bool pdfLayers = true;             // layers that can be switched in a PDF reader
  bool compress = true;              // PDF: pack what is drawn
  bool margins = false;              // a dashed line where the margins are
  bool cutMarks = false;             // print on a larger sheet with marks to cut to size
  double bleed = 0;                  // mm of paper past the cut, with cutMarks
  std::string plotStyles;            // a colour-dependent plot style table (.ctb), or "" for none
  int pane = -1;                     // a model view: which of the four, for its clipping planes
  double patternScale = 1;           // times every linetype pattern
  double pointSize = 1;              // mm across the cross of a point
  double dotHeight = 2.5;            // mm, letters of text dots
  std::string top, bottom;           // a line of text at the top and the bottom edge: file name, date, notes
};

using P2 = std::array<double, 2>;
struct Pen {
  double width = 0.25;               // mm
  Color color{0, 0, 0};
};
struct Item {
  enum Kind { Stroke, Fill, Text, Image } kind = Stroke;
  LayerId layer = kNoLayer;
  std::vector<std::vector<P2>> paths;   // strokes: open lines; fills: closed loops, even-odd
  Pen pen;                              // fills and texts use its colour
  std::vector<double> dashes;           // mm on paper
  bool closed = false;                  // strokes: join the last point to the first
  bool nonzero = false;                 // fills: loops that turn the same way add up
  bool bold = false;                    // texts
  std::string text;
  P2 at{0, 0};                          // text: middle of its baseline; image: lower left corner
  double height = 3, angleDeg = 0;      // text: height of capitals
  double w = 0, h = 0;                  // image size on paper
  std::shared_ptr<const std::vector<std::uint8_t>> rgb;
  int pxW = 0, pxH = 0;
  // Images turned or sheared: where the lower left corner goes is `at`, along the bottom is `across`
  // and up the side is `up`. Both zero = upright, w x h. `paths` cuts the picture to loops.
  P2 across{0, 0}, up{0, 0};
  std::shared_ptr<const std::vector<std::uint8_t>> mask;   // one byte a pixel: how solid
  std::uint8_t alpha = 255;            // see-through lines and fills
};
// Items inside one frame; nothing prints outside it.
struct Group {
  std::optional<Rect> clip;
  std::vector<P2> outline;               // also cut to this shape, when not empty
  std::vector<Item> items;
  std::string note;                     // what went wrong while drawing it, if anything
};
struct Page {
  std::string name;
  double width = 420, height = 297;
  std::vector<Group> groups;
  // Set by withCutMarks: the sheet that is left after cutting, and how far ink goes past it.
  std::optional<Rect> trim, bleed;
};
// Draws a detail as a picture, w x h pixels, top row first, RGB. The app and the command
// line give one that uses the graphics card; without it shaded details print as hidden line.
using Rasterizer = std::function<std::vector<std::uint8_t>(const Document&, const Object& detail, int w, int h, const PrintOptions&)>;
void setRasterizer(Rasterizer r);

Page draw(const Document& doc, LayoutId id, const PrintOptions& opt = {});
// Printing a model view: a sheet of paper, the part of the view that goes on it, the scale
// and where it lies on the paper.
struct ViewPrint {
  DetailView view;                   // the camera; its scale is worked out
  double width = 297, height = 210;  // the paper
  double left = 10, right = 10, top = 10, bottom = 10;  // margins
  enum class Area { View, Extents, Window } area = Area::View;
  double viewWidth = 0, viewHeight = 0;   // what the view shows on screen, mm at the target
  Rect window;                       // Area::Window: mm at the target, right and up from it
  double scale = 0;                  // mm of model for one mm of paper; 0 = as large as fits
  bool centered = true;
  enum class Corner { LowerLeft, LowerRight, UpperLeft, UpperRight } corner = Corner::LowerLeft;
  double offsetX = 0, offsetY = 0;   // from that corner of the printable area
};
// What of the view prints, mm at the target.
Rect printedArea(const Document& doc, const ViewPrint& v, const PrintOptions& opt = {});
// The scale it comes out at: v.scale, or the one that fits.
double printedScale(const Document& doc, const ViewPrint& v, const PrintOptions& opt = {});
Page drawView(const Document& doc, const ViewPrint& v, const PrintOptions& opt = {});
// The page on another sheet of paper, as large as fits inside `margin` mm; never larger than it was unless `grow`.
Page onPaper(const Page& p, double width, double height, double margin = 5, bool grow = false);
// What went wrong while drawing, each thing once: "Page 2: the picture of a detail could not be made". Empty = nothing.
std::string notes(const std::vector<Page>& pages);
std::string pdf(const Document& doc, const std::vector<Page>& pages, const PrintOptions& opt = {});
// The same without a document: `layerNames` says what the pages' layer numbers are called.
std::string pdf(const std::vector<Page>& pages, const PrintOptions& opt, const std::map<LayerId, std::string>& layerNames);
// The page on a sheet `bleed` + mark length larger all round, with marks at the corners where to cut.
Page withCutMarks(const Page& p, double bleed = 3, double mark = 5);
// A sheet to check a printer with: 200 mm lines each way with 10 mm ticks, line widths, and marks
// 5, 10 and 15 mm from the edges to see how close to them it prints.
Page testSheet(double width = 297, double height = 420);
// The dashes of a stroke as a printer takes them: a dot is as long as the pen is wide.
std::vector<double> dashesFor(const Item& item);
// Lines move by dx, dy and grow k times. Used to fit, centre and calibrate.
void transform(Page& p, double kx, double ky, double dx, double dy);
void savePdf(const Document& doc, const std::vector<Page>& pages, const std::string& path, const PrintOptions& opt = {});
// The given pages (empty = all) as one PDF. Returns notes().
std::string exportPdf(const Document& doc, const std::vector<LayoutId>& which, const std::string& path, const PrintOptions& opt = {});
// One page as SVG, in mm, with a group for every layer; and as a picture, RGB, top row first.
std::string svg(const Document& doc, const Page& page, const PrintOptions& opt = {});
struct Picture {
  int width = 0, height = 0;
  std::vector<std::uint8_t> rgb;
};
Picture picture(const Page& page, double dpi);
// One file for every page, by the ending of `path`: .pdf, .svg, .png or .jpg. With several pages their number
// and name go before the ending: "Set.png" gives "Set 1 Plan.png". Returns the files written.
std::vector<std::string> exportPages(const Document& doc, const std::vector<Page>& pages, const std::string& path, const PrintOptions& opt = {});
// Print settings by name, kept with the file.
std::vector<std::string> setups(const Document& doc);
void saveSetup(Document& doc, const std::string& name, const PrintOptions* opt);   // nullptr takes it away
PrintOptions setup(const Document& doc, const std::string& name);                  // throws when there is none
std::string optionsText(const PrintOptions& opt);
PrintOptions optionsFrom(const std::string& text);   // what the text does not say stays as it is by default

}  // namespace ak::layouts
