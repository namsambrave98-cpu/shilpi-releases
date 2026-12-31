// Drawings made from the model: single parts (W), assemblies (A), connections (J) and general
// arrangements (G). The file keeps only a short record of each; its sheet is worked out again from
// the model whenever it is shown, printed or exported, so it is never out of step with it.
#pragma once

#include <akriti/document.hpp>
#include <akriti/layouts.hpp>
#include <akriti/steel/model.hpp>

#include <string>
#include <vector>

namespace ak::steel {

struct Sheet {
  layouts::Page page;
  double scale = 0;                // of the main views, 1:scale
  std::string size;                // "A3"
  std::vector<std::string> notes;  // what could not be shown as it should
  double used = 0;                 // share of the space inside the frame that views and tables take
  int crossed = 0;                 // notes whose leader could not be kept clear
};

// Records for every mark, connection or grid line of one type (W, A, J or G); with `only`, those
// that hold these objects. Keeps the issue and revision of drawings that exist. Returns their ids.
std::vector<int> createDrawings(Document& doc, char type, const std::vector<ObjectId>& only = {});
void deleteDrawings(Document& doc, const std::vector<int>& ids);
void issueDrawings(Document& doc, const std::vector<int>& ids, const std::string& revision);
const DrawingRecord* findDrawing(const Project& pr, int id);

Sheet renderDrawing(const Document& doc, const DrawingRecord& record);
// "Up to date", "Parts modified", "No parts".
std::string drawingState(const Document& doc, const DrawingRecord& record);
// The same for many at once: the marks are worked out only once.
std::vector<std::string> drawingStates(const Document& doc, const std::vector<DrawingRecord>& records);

// One sheet as DXF (R12: lines, filled arrows and text on named layers).
std::string drawingDxf(const layouts::Page& page);
// Writes the drawings (empty: all) into a folder as "pdf", "dxf" or "svg". Returns the files.
std::vector<std::string> exportDrawings(const Document& doc, const std::vector<int>& ids, const std::string& folder,
                                        const std::string& format);

}  // namespace ak::steel
