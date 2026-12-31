// Akriti core: reading and writing files.
//
//   .ish   Design Studio's own document (JSON with exact B-rep geometry; keeps every component), packed as gzip does
//   .akr   the same as plain text, as every version up to 0.6.3 reads it
//   .3dm   Rhino files through openNURBS (curves, surfaces, polysurfaces, layers, names, user text)
//   .skp   SketchUp files, rebuilt as surfaces, solids, curves, blocks and layers (import only)
//   .step  .stp  .iges  .igs   exchange with other CAD through OpenCASCADE
//   .stl   mesh export for printing
//   .dxf   2D curves for laser and CNC cutting (R12, lines, arcs, circles, polylines)
//   .svg   2D curves seen from the top
#pragma once

#include <functional>
#include <akriti/document.hpp>
#include <akriti/draft/db.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ak::io {

struct ImportReport {
  int objects = 0;
  int layers = 0;
  int skipped = 0;                    // objects that could not be converted
  std::vector<std::string> warnings;
  std::string summary() const;
};

struct ExportOptions {
  bool selectedOnly = false;
  bool visibleOnly = true;
  bool keepBlocks = false;            // exportObjects gives the uses of blocks as they are, not what they show
  double stlDeflection = 0.05;        // mm
  double curveTolerance = 0.01;       // mm, for turning splines into polylines in DXF/SVG
};

// Pick the reader by extension. Adds to `doc` inside one undo step.
struct SkpOptions {
  bool joinFlatFaces = true;  // flat faces split by hidden or softened edges become one
  bool joinTriangles = true;  // and flat faces split into triangles by lines SketchUp shows
  bool looseLines = true;     // lines that bound no face
  bool guides = true;
  bool sectionPlanes = true;  // on their own layer, switched off
  bool notes = true;          // text and dimensions
  bool hidden = true;         // hidden things, kept hidden
};
ImportReport importFile(Document& doc, const std::string& path, const SkpOptions& skp = {});
// Pick the writer by extension. Throws std::runtime_error on failure.
void exportFile(const Document& doc, const std::string& path, const ExportOptions& opt = {});

// Native format. Both kinds are read by either name.
void saveAkr(const Document& doc, const std::string& path);
void loadAkr(Document& doc, const std::string& path);  // replaces the document contents
// `extras` are kept in the file beside the model, outside the model and its undo history.
std::string toAkrString(const Document& doc, const std::map<std::string, std::string>& extras = {});
void fromAkrString(Document& doc, const std::string& text, std::map<std::string, std::string>* extras = nullptr);  // packed or not
// What the file at `path` would hold, as a function still to be run. The model is read now; turning what was
// read into text and packing it touch nothing of the model, so that part may run on another thread.
std::function<std::string()> akrFileLater(const Document& doc, const std::string& path, const std::map<std::string, std::string>& extras = {});
// What a file of that name holds: packed for .ish, as it is for any other.
std::string fileText(const std::string& path, const std::string& text);
// gzip, on several threads. What is not packed is unpacked to itself; a damaged file throws std::runtime_error.
std::string packText(const std::string& text);
std::string unpackText(const std::string& bytes);
bool isPacked(const std::string& bytes);

// Individual formats.
// DWG and DXF are read by the program's converter, which the app hands to the core here.
using DrawingReader = std::function<bool(const std::string& path, draft::MemDb& db, std::string& why)>;
void setDrawingReader(DrawingReader reader);
// The model space of a drawing as curves of the model, in mm, on layers of the same names.
ImportReport importDrawing(Document& doc, const draft::MemDb& db);
ImportReport importSkp(Document& doc, const std::string& path, const SkpOptions& options = {});
ImportReport importStep(Document& doc, const std::string& path);
ImportReport importIges(Document& doc, const std::string& path);
ImportReport import3dm(Document& doc, const std::string& path);
ImportReport rescue3dm(Document& doc, const std::string& path);   // what can still be read of a damaged file
void exportStep(const Document& doc, const std::string& path, const ExportOptions& opt);
void exportIges(const Document& doc, const std::string& path, const ExportOptions& opt);
void export3dm(const Document& doc, const std::string& path, const ExportOptions& opt);
void exportDxf(const Document& doc, const std::string& path, const ExportOptions& opt);
void exportSvg(const Document& doc, const std::string& path, const ExportOptions& opt);

// The same .3dm data in memory, for handing geometry to another program.
// `version` is the Rhino version to write for (8), or 0 for the newest.
ImportReport import3dmBytes(Document& doc, const std::vector<std::uint8_t>& bytes);
std::vector<std::uint8_t> export3dmBytes(const Document& doc, const ExportOptions& opt = {}, int version = 0);

// Akriti's own .3dm, the usual file of the 3D side: a Rhino 7 file with every object in it, hidden ones
// too. `extras` travel in the document's user text, packed, for what Rhino has no place for.
void save3dm(const Document& doc, const std::string& path, const std::map<std::string, std::string>& extras);
// What save3dm put there. Empty when Akriti did not write the file, or when another program (Rhino)
// has saved it since: its geometry is then the truth.
std::map<std::string, std::string> read3dmExtras(const std::string& path);

bool has3dmSupport();
std::vector<std::string> importExtensions();
std::vector<std::string> exportExtensions();

// Objects an export covers, in id order.
std::vector<ObjectPtr> exportObjects(const Document& doc, const ExportOptions& opt);

}  // namespace ak::io
