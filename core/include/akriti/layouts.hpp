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
const Layout* byName(const Document& doc, const std::string& name);  // by name, or by number from 1
std::string freeName(const Document& doc, const std::string& base = "");
// Bring pages with what is on them from another document. Layers are matched by path.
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
std::string scaleText(const DetailView& d, double unitMm = 1);  // "1:10", "2:1", "NTS" for perspectives; unitMm: mm in one unit of the file

// Page point to model point on the plane through the target, and back. Parallel details
// are exact; perspective ones follow the line of sight. False when behind the eye.
Vec3 toModel(const Object& detail, double x, double y);
bool toPage(const Object& detail, const Vec3& p, double& x, double& y);
// The detail under a page point: the last made on top.
ObjectPtr detailAt(const Document& doc, LayoutId id, double x, double y);

// A new detail on the page: layers whose "New detail on" is off start off in it.
ObjectId addDetail(Document& doc, LayoutId id, const Rect& frame, const std::string& kind = "Top", double scale = 0);
// Change a detail's view as one undo step.
void editDetail(Document& doc, ObjectId id, const std::string& label, const std::function<void(DetailView&)>& f);

// ---- printing --------------------------------------------------------------------------------
enum class ColorMode { Print, Display, Grayscale };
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
  bool margins = false;              // a dashed line where the margins are
  int pane = -1;                     // a model view: which of the four, for its clipping planes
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
  std::string text;
  P2 at{0, 0};                          // text: middle of its baseline; image: lower left corner
  double height = 3, angleDeg = 0;      // text: height of capitals
  double w = 0, h = 0;                  // image size on paper
  std::shared_ptr<const std::vector<std::uint8_t>> rgb;
  int pxW = 0, pxH = 0;
};
// Items inside one frame; nothing prints outside it.
struct Group {
  std::optional<Rect> clip;
  std::vector<Item> items;
  std::string note;                     // what went wrong while drawing it, if anything
};
struct Page {
  std::string name;
  double width = 420, height = 297;
  std::vector<Group> groups;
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
std::string pdf(const Document& doc, const std::vector<Page>& pages, const PrintOptions& opt = {});
void savePdf(const Document& doc, const std::vector<Page>& pages, const std::string& path, const PrintOptions& opt = {});
// The given pages (empty = all) as one PDF.
void exportPdf(const Document& doc, const std::vector<LayoutId>& which, const std::string& path, const PrintOptions& opt = {});

}  // namespace ak::layouts
