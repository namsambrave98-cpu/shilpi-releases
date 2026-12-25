// Akriti drafting: drawings as plain text (.akd), and plotting to PDF.
//
// The .akd text is also what the DWG and DXF converter (tools/dwg) reads and
// writes, so the drafting code itself needs no DWG library.
#pragma once

#include <akriti/draft/db.hpp>
#include <akriti/types.hpp>

#include <map>
#include <set>
#include <string>
#include <vector>

namespace ak::layouts {   // akriti/layouts.hpp, kept out of here: its names would clash with the drawing's
struct Page;
struct Item;
}

namespace ak::draft {

// `pictures`: also write how each dimension looks and how large its picture files in `folder` are, for the DWG converter.
std::string writeDrawing(const MemDb& db, bool pictures = false, const std::string& folder = "");
// Replaces everything in `db`. False with a reason when the text is not a drawing.
bool readDrawing(const std::string& text, MemDb& db, std::string& why);

struct PlotJob {
  std::string space;                    // "" = model
  double width = 420, height = 297;     // paper, mm
  double margin = 5;
  double unit = 1, ox = 0, oy = 0;      // layouts: mm per paper unit, sheet corner in paper units
  Box2 window;                          // what to plot, drawing units; model only
  double scale = 0;                     // paper mm per drawing unit; 0 = fit
  bool centre = true;
  double offX = 0, offY = 0;            // mm from the lower left margin when not centred
  bool lineweights = true;
  std::string colours = "Colour";       // Colour, Monochrome, Grey
  std::string folder;                   // where the drawing is, to find its pictures
  std::string plotStyles;               // "" none, "monochrome", "grayscale" or the path of a .ctb file
  bool cutMarks = false;                // on a larger sheet, with marks to cut to size
  double bleed = 0;                     // mm past the cut
};
// Where a plot of the model lands: the part shown, paper mm per unit, and its middle on the paper.
struct ModelPlot { Box2 window; double mm = 1; P2 middle; };
ModelPlot modelPlot(const MemDb& db, const PlotJob& job);
// One page of the drawing as printing has it, the same kind of page the 3D layouts make, so that
// one PDF writer and one printer serve both. `layers` gets the names of its layer numbers.
layouts::Page plotPage(const MemDb& db, const PlotJob& job, std::map<std::string, LayerId>* layers = nullptr,
                       std::map<std::string, std::shared_ptr<const layouts::Item>>* pictures = nullptr);
// A PDF file's bytes, all lines and letters as vectors.
std::string plotPdf(const MemDb& db, const PlotJob& job);
std::string plotPdf(const MemDb& db, const std::vector<PlotJob>& pages);
// The same page by page, each from any drawing.
class PdfBook {
 public:
  PdfBook();
  ~PdfBook();
  void add(const MemDb& db, const PlotJob& job, const std::string& title = "");   // titles become the PDF's own list of pages
  std::size_t pages() const;
  std::string finish();

 private:
  std::vector<layouts::Page> pages_;
  std::map<std::string, LayerId> layers_;
  std::map<std::string, std::shared_ptr<const layouts::Item>> pictures_;   // each picture file read once
};

}  // namespace ak::draft
