// What the 3D Print window and the 2D Plot window share: where the pages go (PDF or printer),
// plot style tables, cut marks and calibration, the page preview, and the sheet template window.
#pragma once

#include "printer.hpp"

#include <imgui.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ak::app {

struct PrintDestination {
  bool toPrinter = false;
  printer::Settings printer;
  std::string plotStyles;                              // "", "monochrome", "grayscale" or a .ctb file
  bool cutMarks = false;
  double bleed = 3;
  std::map<std::string, std::pair<double, double>> calibration;   // by printer name

  // The lists, asked for once.
  std::vector<std::string> printers;
  std::vector<printer::Paper> papers;
  std::string papersFor;
  bool listed = false;
};
// The one in use; read from the settings folder the first time.
PrintDestination& printDestination();
void savePrintDestination();

// The controls of a destination. `said` gets a line for the command history (test print).
void destinationFields(PrintDestination& d, const std::function<void(const std::string&)>& said);
// Pages with the cut marks asked for, ready for a PDF or a printer.
std::vector<layouts::Page> marked(std::vector<layouts::Page> pages, const PrintDestination& d);
// The settings for one job, calibration included.
printer::Settings jobSettings(const PrintDestination& d, bool color);

// A page as it will print, `scale` screen pixels for a mm, its top left corner at `at`.
void drawPagePreview(ImDrawList* dl, const layouts::Page& p, ImVec2 at, float scale);

// "New sheet from template": the template, paper, margins and the words of the title block.
struct SheetTemplateWindow {
  bool open = false, front = false;
  int templ = 0, size = 3;                             // index into the templates and paper sizes
  bool landscape = true, drawing = true;               // a viewport or detail showing the drawing
  double width = 420, height = 297, margin = -1;
  std::string name;
  std::map<std::string, std::string> words;
  // True when Create was pressed; then every field above says what to make.
  bool draw(std::string& templateName, double& w, double& h);
};

}  // namespace ak::app
