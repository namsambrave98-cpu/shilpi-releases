// A nesting job, as the Nesting screen holds it: parts, sheets, settings, the layouts found, and
// what can be written out of them. No window system in here, so it is all tested headless.
//
// Lengths in a job are millimetres, whatever unit the drawing it came from is in.
#pragma once

#include <akriti/draft/db.hpp>
#include <akriti/nesting.hpp>

#include <atomic>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak::draft::nesting {

// ---- reading parts out of drawn objects --------------------------------------------------------
struct Loop {
  std::vector<P2> pts;
  std::vector<Id> ids;                      // the objects that make it
  Box2 box;
  double area = 0;
  int parent = -1, depth = 0;
};
struct FoundPart {
  int loop = 0;                             // its outline
  std::vector<int> holes;
  std::vector<Id> ids;                      // everything that travels with it
  std::string name;
  int quantity = 1;
  Id nameId = 0;                            // the text that gave the name
};
struct Found {
  std::vector<Loop> loops;
  std::vector<FoundPart> parts;
  int loose = 0, doubled = 0;
};
// What the objects on a layer are for.
enum class Use { Cut, Attach, Ignore };
const char* useName(Use u);
// `use`: asked for each object; empty = everything may make an outline.
Found findParts(const Db& db, const std::vector<Id>& ids, const std::function<Use(const Entity&)>& use = {});
// "x4", "QTY 4", "4 NOS" on their own, or after a name: "Lock A x4". `rest` is what is left.
bool quantityIn(const std::string& text, int& qty, std::string& rest);
double unitsPerMm(const Tables& t);

struct LayerInfo {
  std::string name;
  int colour = 7;
  int objects = 0;
  Use use = Use::Cut;                       // the guess
};
std::vector<LayerInfo> layersOf(const Db& db, const std::vector<Id>& ids);
Use guessUse(const std::string& layer);

// ---- the job -------------------------------------------------------------------------------------
constexpr const char* kModeNames[4] = {"Automatic", "General", "Ribbons", "Surfaces"};   // in the order of nest::Mode
constexpr const char* kPriorityNames[5] = {"Highest", "High", "Normal", "Low", "Lowest"};

struct Part {
  std::string name;
  std::vector<Entity> objects;              // about the lower left corner of the outline, mm
  nest::Poly outline;                       // the same frame
  std::vector<nest::Poly> holes;
  int quantity = 1;
  int rotation = -1;                        // allowed turns: 0 as drawn only, 90, 180, or -1 any angle
  double tilt = 0;                          // degrees either side of each allowed turn
  bool mirror = false;
  int priority = 2;                         // index into kPriorityNames
  double width() const;
  double height() const;
  double area() const;                      // outline less holes
  double cutLength() const;                 // outline and holes
  int pierces() const { return 1 + static_cast<int>(holes.size()); }
};

struct Sheet {
  std::string name;
  double length = 2440, width = 1220;       // along x and along y
  int quantity = 100;
};

struct Settings {
  double spacing = 5;
  bool uniformEdge = true;
  double top = 10, left = 10, right = 10, bottom = 10;
  bool fixedRun = true;                     // stop by itself after runSeconds
  int runSeconds = 600;
  int direction = 0;                        // degrees: parts gather towards the left (0), bottom (90), right (180), top (270)
  bool partInPart = true;
  nest::Mode mode = nest::Mode::Auto;       // the way of searching
  double costPerM2 = 0;
};

struct Job {
  std::vector<Part> parts;
  std::vector<Sheet> sheets;
  Settings set;
  Tables tables;                            // layers, line types and text styles the parts use
  int totalQuantity() const;
};

// Takes the parts found in `db` into the job (identical ones are counted together). Returns how many pieces came in.
struct Imported {
  int parts = 0, pieces = 0, loose = 0, doubled = 0;
};
Imported addParts(Job& job, const Db& db, const std::vector<Id>& ids, const std::map<std::string, Use>& layers,
                  const std::string& fallbackName, bool groupSame = true);
Part rectanglePart(const std::string& name, double x, double y, int quantity);
Part circlePart(const std::string& name, double radius, int quantity);
Part ringPart(const std::string& name, double outer, double inner, int quantity);
void turnPart(Part& p, double degrees);    // the shape itself, about its own box
void flipPart(Part& p, bool horizontal);

// Strongly bent strips take a lot of sheet, as nothing gets into their bends. Cuts the ones where it saves most
// in two, at the best place, with a right-angled arrow and a notch for it as joint. The two parts are named
// after the one with a and b (1 and 2 when the name ends in a letter already), on the metal too. Parts with
// holes, plates, and frame parts with slots stay whole.
struct SplitOptions {
  int most = 50;                            // so many pieces are cut, copies counted
  double shortest = 400;                    // mm along the middle that each piece keeps
  double widest = 60;                       // mm: wider strips stay whole; 0 = any width
  std::set<int> only;                       // parts to choose from; empty = all
};
struct BentSplit {
  std::string name, from;
  double run = 0;                           // mm along its middle
  double saves = 0;                         // mm2 of pocket its cut opens; on the first of the two
};
std::vector<BentSplit> splitBent(Job& job, const SplitOptions& o = {});

// Parts and sheets from a table: Type, Name, Quantity, Rotation, Tilt, CanMirror, Priority, IsSheet, Value1, Value2.
// `file` opens a drawing named by a "File" line. Lines that could not be used are written to `notes`.
using OpenDrawing = std::function<bool(const std::string& path, MemDb& db, std::string& why)>;
void addCsv(Job& job, const std::string& text, const OpenDrawing& file, std::string& notes);

// ---- layouts ------------------------------------------------------------------------------------
struct Placed {
  int part = 0, copy = 0;
  Xform m;                                  // from the part's frame to the sheet's
};
struct SheetLayout {
  std::string name;                         // the sheet size used
  double length = 0, width = 0;
  std::vector<Placed> parts;
  double partArea = 0;
  double reach = 0;                         // how far the parts go from the side they gather at, border included
  double util = 0;                          // part area of the whole sheet
  double utilToEnd = 0;                     // of the sheet up to where the parts end
};
struct Layout {
  std::vector<SheetLayout> sheets;
  std::vector<int> unplaced;                // for each part
  double seconds = 0;                       // when it was found
  int placed = 0, wanted = 0;
  double partArea = 0, sheetArea = 0;
  double util = 0;                          // whole sheets, the last one only as far as it is filled
  double length = 0;                        // sheets before the last, plus how far the last is filled, along the direction
  nest::Result raw;                         // as the nester gave it, for checking
};
// Sheets with the same parts in the same places count as one nest made several times.
struct Nest {
  int first = 0;                            // a sheet that shows it
  int times = 1;
  std::vector<int> sheets;
};
std::vector<Nest> nestsOf(const Layout& l);

// Runs the job on the calling thread; `found` hears of each better layout. Returns the best.
Layout run(const Job& job, const std::atomic<bool>* stop, const std::function<void(const Layout&)>& found = {},
           const std::function<void(double)>& progress = {});
// Why the job cannot be run, or nothing.
std::string cannotRun(const Job& job);
// Pairs of parts closer than the spacing, and parts in a sheet's border.
int clashes(const Job& job, const Layout& l);

// ---- what comes out --------------------------------------------------------------------------------
struct DrawOptions {
  bool sheetOutlines = true;
  std::string sheetLayer = "sheet";
  bool singleLayer = false;
  std::string partsLayer = "--NestedParts--";
  bool labels = false;                      // the part's name on each piece that has none
  bool statistics = false;                  // a line of figures under each sheet
  int orientation = 0;                      // the whole nest turned: 0, 90, 180, 270
  int only = -1;                            // one nest (index into nestsOf), or all sheets
};
// Puts the sheets, side by side from `at`, into `db` (its unit is honoured).
std::vector<Id> draw(const Job& job, const Layout& l, const DrawOptions& o, Db& db, P2 at);
// A drawing holding one part, or the nested sheets, ready to be written to DXF or DWG.
void partDrawing(const Job& job, int part, MemDb& out);
void layoutDrawing(const Job& job, const Layout& l, const DrawOptions& o, MemDb& out);

std::string partDataCsv(const Job& job);
std::string summaryCsv(const Job& job, const Layout& l);
// Pages of HTML that print well. `detailed`: one page for each nest, with its picture and parts.
std::string reportHtml(const Job& job, const Layout& l, bool detailed, const std::string& title, const std::string& when);
// An SVG picture of one sheet, `width` pixels wide.
std::string sheetSvg(const Job& job, const SheetLayout& s, double width, bool ids);

// The job as text, to keep and open again.
std::string writeJob(const Job& job);
bool readJob(const std::string& text, Job& job, std::string& why);

}  // namespace ak::draft::nesting
