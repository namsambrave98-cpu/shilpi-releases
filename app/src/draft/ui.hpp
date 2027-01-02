// The Draft persona: a drafting screen with a ribbon, drawing tabs, a command
// line that talks back, layers, properties and sheets. The drawing itself and
// all commands live in akriti/draft; this is only what you see and touch.
#pragma once

#include "../chord.hpp"
#include "../print_dest.hpp"
#include "canvas.hpp"
#include "nesting_screen.hpp"

#include <akriti/draft/engine.hpp>
#include <akriti/draft/hatch.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/sheetset.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/lisp.hpp>

#include <imgui.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ak::app {

// `angle`: this direction of the drawing points to the right on screen.
struct DraftView {
  draft::P2 center;
  double pixel = 1;
  bool fit = true;
  double angle = 0;
  draft::P2 toEye(draft::P2 v) const { return angle == 0 ? v : draft::Xform::rotate({}, -angle)(v); }     // directions only
  draft::P2 toPlan(draft::P2 v) const { return angle == 0 ? v : draft::Xform::rotate({}, angle)(v); }
  bool operator==(const DraftView&) const = default;
};

// A sheet as it is drawn: the paper, each viewport, the white rectangle.
struct SheetScene { Scene paper; std::map<draft::Id, Scene> ports; std::map<draft::Id, std::pair<Batch, std::uint64_t>> edges; Batch sheet; std::string key; };

struct Drawing {
  explicit Drawing(std::function<void(const std::string&)> print) : session(db, std::move(print)) {}
  const std::uint64_t key = [] { static std::uint64_t n = 0; return ++n; }();   // tells the drawings apart; the 3D side keeps each one's model by it
  std::vector<std::pair<draft::P2, draft::P2>> above;   // what only the model holds, seen from above
  std::uint64_t aboveRev = 0;                          // changes with `above`, never the same for two
  draft::MemDb db;
  draft::Session session;
  std::unique_ptr<draft::Session> aside;     // a command that runs inside the one that waits, such as ZOOM
  std::string name, path;                    // path empty: never saved
  std::string source;                        // private copy of the DWG or DXF it came from
  std::uint64_t saved = 0;                   // db.change() when last saved
  std::map<std::string, DraftView> views;
  std::vector<std::pair<std::string, DraftView>> back;   // for zoom previous
  Scene model;
  SheetScene sheet;
  // Working on the model through a viewport: db.space is the model then, and the screen still shows the sheet.
  struct Port { draft::Id id = 0; std::string sheet; DraftView eye, was; explicit operator bool() const { return id != 0; } } port;
  const std::string& shown() const { return port ? port.sheet : db.space; }
  std::string folder;                        // where the drawing is, for its pictures and attached drawings
  bool dirty() const { return db.change() != saved; }
  DraftView& view() { return port ? port.eye : views[db.space]; }
  const DraftView& view() const { static const DraftView none; if (port) return port.eye; auto i = views.find(db.space); return i == views.end() ? none : i->second; }
};

struct DraftPrefs {
  bool osnap = true, ortho = false, polar = true, otrack = true, grid = false, snap = false, dyn = true, lwt = false, qp = false, rules = true;
  unsigned snapMask = draft::SnapEnd | draft::SnapMid | draft::SnapCenter | draft::SnapIntersection | draft::SnapExtension;
  double polarStep = 90, gridStep = 10, snapStep = 10;
  int background = 0x212830;
  float crosshair = 5;                      // percent of the drawing area
  float pickbox = 5, aperture = 9, gripSize = 5;   // half sizes in pixels
  int commandLines = 3;
  bool properties = true, ribbon = true, drawTools = true, wheelReverse = false, rightClickEnter = false, dragSelectedOnly = true, pickAdd = true;
  int autosaveMinutes = 10;
  float drawWidth = 116;                    // of the tools on the left in the named layout
  std::string sheetSet;                     // the one that was open last
};

inline bool escapeTaken = false;             // Escape closed a list this frame, so the window under it stays

// A window that Escape closes, in the middle of the screen the first time.
void openWithSystem(const std::string& p);
std::optional<std::string> readText(const std::string& path);
bool writeText(const std::string& path, const std::string& text);   // whole or not at all
std::string ownFile(const std::string& name);                       // in the folder with the user's settings
draft::PlotJob plotJob(const draft::MemDb& db, const std::string& layout);
void hatchTile(ImDrawList* dl, ImVec2 p, float z, const draft::HatchPattern& k);
bool beginWindow(const char* title, bool* open, ImVec2 size, float k, bool stays = false);   // `stays`: Escape does not close it

class DraftUi {
 public:
  void ground(float solid);               // how much of the panels' colour is left, for the glass looks
  bool nesting() const { return nest_.open(); }
  void named(bool on) { named_ = on; }    // names on the tools, and those that draw on the left
  void print(const std::string& s);       // a line on the drafting screen's command line
  ImVec4 canvasRect() const { return {areaPos_.x, areaPos_.y, areaSize_.x, areaSize_.y}; }  // x, y, width, height
  // A part of the drawing area (x, y, width, height) once more, `k` times the screen's pixels: the
  // drawing alone, no cursor or grips.
  std::vector<std::uint8_t> shot(float k, ImVec4 part, int& w, int& h);
  struct Host {
    std::function<void()> toModel;           // switch to the 3D persona
    std::function<void()> toBim;
    std::function<void()> toStructural;
    std::function<void()> toSketch;
    std::function<void()> sketchView;        // freeze the drawing area and sketch over it
    std::function<void(ImVec2)> sketchChoices;  // size and frame for that, shown at this corner
    std::function<void()> quit;              // asked to close Akriti
    std::function<void()> updates;           // "Check for updates"
    std::function<void(const std::string&)> openOther;     // not a drawing: hand it to the 3D side
    std::function<void()> options;           // the Options window, shared by all screens
    // A drawing and its model are one file, and the 3D side looks after it.
    std::function<bool(std::uint64_t)> modelChanged;
    std::function<bool(bool)> save;          // the current drawing with its model; true: as a new file
    std::function<void(std::uint64_t)> close;              // one drawing tab: ask first
  };
  DraftUi(render::Gpu& gpu, Host host);
  ~DraftUi();
  void goodbye() { savePrefs(); }
  // ---- this drawing's sheets, for the one print list (sheets.cpp)
  std::vector<std::string> printSheets(std::uint64_t key);   // layouts with something on them
  // One of them as a page. `colours` "" = as its page setup says, "Grey" or "Monochrome"; `layers` gets layer names.
  layouts::Page printPage(std::uint64_t key, const std::string& layout, const std::string& colours, std::map<LayerId, std::string>* layers = nullptr);
  bool takeListAsked() { return std::exchange(listAsked_, false); }
  // ---- the drawings, for the side that keeps them together with their models
  Drawing& current() { return d(); }
  Drawing* find(std::uint64_t key);
  std::vector<std::uint64_t> drawings() const;
  void select(std::uint64_t key);
  std::unique_ptr<Drawing> blank(const std::string& name);    // empty, with the usual tables
  std::uint64_t add(std::unique_ptr<Drawing> k);             // a new tab, made current
  // The current drawing without leaving anything half way: only for a moment, and then back again.
  void turnTo(std::uint64_t key) {
    for (std::size_t i = 0; i < docs_.size(); ++i)
      if (docs_[i]->key == key) cur_ = int(i);
  }
  std::uint64_t fresh();                                     // a new untitled drawing, made current
  void remove(std::uint64_t key);
  bool dirty(const Drawing& k) const { return k.dirty() || (host_.modelChanged && host_.modelChanged(k.key)); }
  bool saveTo(const std::string& path);      // DWG, DXF or AKD
  void settle();                             // leave a command that is half way
  void attachLinked(Drawing& k) { loadXrefs(k); }   // attached drawings and pictures, after reading
  // The part of the model space on screen: its middle, how much of it from top to bottom, how many pixels that is.
  struct Framing { draft::P2 center; double height = 0, pixels = 0; };
  std::optional<Framing> framing() const;
  void frameTo(draft::P2 center, double height);
  bool rescue();   // safety copies of every unsaved drawing; false when there was none
  void settings();                           // the page of this screen in the Options window
  std::map<std::string, std::string>& ownKeys() { return keys_; }   // keys to commands; an empty one turns the keys off
  static const std::vector<Shortcut>& usualKeys();
  void keepSettings() { savePrefs(); }

  void frame();
  bool open(const std::string& path);        // DWG, DXF or AKD
  void run(const std::string& line);         // as if typed; ';' or a line end is Enter
  static bool handles(const std::string& path);
  std::string title() const;
  bool resting() const;                      // nothing moves: frames can wait for the mouse
  bool dirty() const;

  // Any drawing file (.dwg, .dxf, .akd, a PDF page) into `db`. The model side imports drawings with it too.
  bool readFile(const std::string& path, draft::MemDb& db, std::string& notes, std::string* copy = nullptr);

 private:
  using P2 = draft::P2;
  using Id = draft::Id;
  using Entity = draft::Entity;
  struct Button { const char* icon; const char* label; const char* cmd; std::vector<Button> more; };
  struct Panel { const char* title; std::vector<Button> big, rows; bool labels = false; int kind = 0; const char* key = ""; };

  Drawing& d() { return *docs_[std::size_t(cur_)]; }
  const Drawing& d() const { return *docs_[std::size_t(cur_)]; }
  draft::Session& ses() { return d().aside && d().aside->busy() ? *d().aside : d().session; }
  bool startAside(const std::string& line);  // false when that command has to have the screen to itself
  // ui.cpp: bars, ribbon, command line, keys
  void quickBar(ImVec2 p, ImVec2 size);
  void ribbon(ImVec2 p, ImVec2 size);
  float panel(const Panel& p, float h, bool measure);
  static const std::vector<Panel>& panels(int tab);
  void propertyBoxes(ImVec2 at);
  // the named layout, as on the 3D screen
  bool named_ = true;
  int ran_ = 0;                             // counts what was run from a button
  void namedButton(const Button& b, ImVec2 size, bool tile, float icon, bool bare = false);
  void namedList(const char* popup, const std::vector<Button>& list, const char* title);
  void namedPanels(ImVec2 pos, ImVec2 size);
  void drawColumn(ImVec2 pos, ImVec2 size);
  void layerTools(ImVec2 at);
  bool iconButton(const char* id, const char* icon, const char* label, ImVec2 size, bool on, const std::string& tip, int style);
  void toolButton(const Button& b, ImVec2 size, int style);
  void fileTabs(ImVec2 p, ImVec2 size);
  void spaceTabs(ImVec2 p, ImVec2 size);
  void commandLine(ImVec2 p, ImVec2 size);
  bool optionList(ImVec2 at, const std::vector<std::string>& keys);
  void statusBar(ImVec2 p, ImVec2 size);
  void keys();
  void submit(bool enterKey);
  void typed(const std::string& s);
  void requests();
  void answerAhead();
  void request(const draft::UiRequest& r);
  void newDrawing();
  void setUpNesting();
  void closeDrawing(int i);
  void doUndo(bool redo);

  // view.cpp: the drawing area
  void drawingArea(ImVec2 p, ImVec2 size);
  void layoutArea(ImVec2 p, ImVec2 size, const Scene::Settings& st);
  void drawSheet(Canvas& c, SheetScene& sc, const std::string& name, const Placement& v, int W, int H, const Scene::Settings& st, bool frame, const Ink& ink);
  void plotPreview(ImVec2 at, ImVec2 size, const draft::PlotJob& j);
  void mouse(bool hovered);
  void leftClick(bool shift);
  void finishWindow(P2 to, bool shift);
  void findSnap(P2 raw);
  void findSnapFree(P2 raw);
  void pressTab();
  void pressed();
  bool startDrag();
  void dragging();
  void suggest(ImVec2 at);
  void overlay(ImDrawList* dl);
  void contextMenu();
  void highlight();
  ImVec2 toScreen(P2 p) const;
  P2 toWorld(ImVec2 s) const;
  void zoomTo(const draft::Box2& b, double margin = 1.06);
  void zoomPoints(const std::vector<P2>& pts, double margin);
  void syncPort();                           // the viewport and what is seen through it follow each other
  void enterPort(Id id);
  void leavePort();
  ImVec4 portBox() const;                    // the active viewport on screen: x0 y0 x1 y1
  std::vector<P2> screenBox(P2 a, P2 b) const;   // the four corners of an upright box on screen
  void zoomExtents();
  void zoomAt(P2 at, double factor);
  void remember();
  Placement placement() const;
  void ensureLayout();

  // panels.cpp: windows
  void properties(ImVec2 p, ImVec2 size);
  void windows();
  void layerWindow();
  void draftingSettings();
  void dimStyleWindow();
  void dimensionRows(const draft::Entity& first, const std::function<void(const std::string&, const std::function<void(draft::Entity&)>&)>& each);
  void restyle(const std::string& from, const std::string& to, draft::Tables t);
  void textStyleWindow();
  void linetypeWindow();
  void unitsWindow();
  void helpWindow();
  void historyWindow();
  void hatchWindow();
  bool hatching();                                    // a command with the hatch window is running
  bool editHatch_ = false;                            // asked for in Properties
  bool overHatch_ = false;                            // the mouse is at that window
  void insertWindow();
  void textEditor();
  void selectWindow();
  void pointStyleWindow();
  void tableWindow();
  void layoutWindow();
  void referencesWindow();
  void viewsWindow();
  void kindsPopup();
  bool blockTile(const draft::Tables& t, const std::shared_ptr<const draft::BlockDef>& b, float z);

  // extras.cpp
  void settingsByName();
  void designCenter();
  void toolPalettes();
  void compareWith();
  void keepText(const std::string& text, bool script);
  bool colorCombo(const char* id, draft::Props& p, float w, bool byLayer);
  bool colorPopup(int& index, std::optional<std::uint32_t>& rgb, bool byLayer);
  bool linetypeCombo(const char* id, std::string& v, float w, bool byLayer);
  bool lineweightCombo(const char* id, int& v, float w, bool byLayer);
  void layerCombo(float w);
  bool layerPicker(const char* id, std::string& v, float w);
  void edit(const std::string& label, const std::function<void()>& f);
  void changeTables(const std::string& label, const std::function<void(draft::Tables&)>& f);
  bool lengthField(const char* id, double& v, float w = -1, bool plain = false);
  bool numberField(const char* id, double& v, float w = -1) { return lengthField(id, v, w, true); }   // no feet and inches

  // files.cpp
  bool save(bool as) { return host_.save(as); }
  void openDialog();
  bool loadXref(Drawing& k, const std::string& block);                  // read an attached drawing again
  void loadXrefs(Drawing& k);
  bool fillXrefs(draft::MemDb& db, const std::string& folder, std::vector<std::string> above, std::vector<std::string>& missing, const std::string& only = "");
  void attachXref(bool overlay);
  struct PdfWants { bool lines = true, fills = true, texts = true, pictures = true, oneLayer = false; };
  bool readPdf(const std::string& file, int page, bool objects, draft::MemDb& db, std::string& notes, const std::string& pictures);
  std::vector<std::pair<double, double>> pdfPages(const std::string& file);
  void attachPdf(const std::string& file, int page);
  std::shared_ptr<draft::Clipboard> pdfObjects(const std::string& file, int page, const PdfWants& w);
  void choosePdf(std::string file, bool objects);          // asks for the file when it is empty, and for the page when there are more
  void pdfWindow();
  void fieldWindow();
  void drawRules(const Placement& v);                      // constraints: sizes into the picture ...
  void rulesOverlay(ImDrawList* dl);                       // ... and signs over it
  bool ruleClicked();
  void ruleMenu();
  void parametersWindow();
  bool setSize(const std::string& name, const std::string& worth);
  bool keepSizes(const draft::Tables& t);
  struct Sign { ImVec2 lo, hi; int at; };
  std::vector<Sign> signs_;
  std::vector<std::pair<draft::Box2, int>> sizeSpots_;
  Batch rulesBatch_;
  Batch aboveBatch_;                        // the model's own things, from above
  std::uint64_t aboveShown_ = 0;
  double abovePixel_ = 0;
  std::uint64_t rulesKey_ = 0;
  int rule_ = -1;
  bool ruleOpen_ = false, parameters_ = false;
  std::string ruleText_;
  void spellWindow();
  struct { bool open = false; int kind = 0, unit = 0, places = 2, date = 0; bool name = true; std::string format = "dd/MM/yyyy", block, code; } field_;
  std::string spellTo_, spellFor_;
  void pdfInPlace(draft::Id id, bool keep);
  struct { bool open = false, objects = false; std::string file; std::vector<std::pair<double, double>> pages; int page = 1; PdfWants want; } pdf_;
  void attachPicture();
  std::string written(const std::string& path) const;                   // relative to the drawing where that works
  void setFolder(Drawing& k, const std::string& path);
  void writeBlock();
  void runScript();
  void playScript(const std::string& path);
  void routinesWindow();                                   // sheets.cpp: APPLOAD
  void loadRoutine(const std::string& path, bool atStart);
  void messageWindow();
  bool routines_ = false, started_ = false;
  std::vector<std::string> messages_;                      // (alert) of a routine
  void plotWindow();
  bool listAsked_ = false;                                 // the list of every sheet, on the 3D screen
  std::vector<draft::PlotJob> plotJobs() const;
  bool plotPdf(const std::string& path);
  void sheetWindow();                                      // sheets.cpp: the sheet set
  void keepSet();
  bool openSet(std::string file);                          // asks for it when empty
  void newSet();
  int addSheets(const std::string& file);
  bool newSheet(const std::string& number, const std::string& title, const std::string& group);
  void openSheet(const draft::Sheet& s);
  void plotSet();
  struct Book { std::vector<draft::Sheet> sheets; std::size_t at = 0; draft::PdfBook pdf; std::unique_ptr<Drawing> read; std::string to, missed; bool show = true; };
  std::unique_ptr<Book> book_;                             // while a set is being plotted
  bool sheets_ = false, setShow_ = true;
  int setSel_ = -1;
  struct { std::string number, title, group; } newSheet_;
  void autosave();
  void loadPrefs();
  void savePrefs() const;
  void keepWords() const;                                  // those added to the dictionary

  render::Gpu& gpu_;
  Host host_;
  Canvas canvas_;
  NestingScreen nest_;                                     // NEST: over the whole screen while open
  std::vector<std::unique_ptr<Drawing>> docs_;
  int cur_ = 0, untitled_ = 0;
  DraftPrefs prefs_;
  std::map<std::string, std::string> keys_;

  // command line
  std::deque<std::string> log_;
  std::string typed_;
  std::vector<std::string> history_;
  int historyAt_ = -1, suggestAt_ = -1;
  std::vector<std::string> recent_;
  std::deque<std::string> ahead_;            // option names a menu entry gives later; "*" waits for the user's answer first
  std::string aheadPrompt_;
  bool logToEnd_ = true;

  // drawing area
  ImVec2 areaPos_{0, 0}, areaSize_{0, 0};  // zero until the first frame
  float ui_ = 1;                             // interface scale
  P2 raw_, cursor_;                          // mouse in the drawing, before and after snapping
  bool over_ = false;
  struct Hit { P2 p; unsigned kind = 0; } snap_;
  struct Guide { P2 o; double angle; bool fromBase; const char* name = nullptr; };
  std::vector<Guide> guides_;                // lines the cursor is held to right now
  std::vector<P2> track_;                    // points picked up for tracking
  std::vector<std::pair<P2, double>> trackDirs_;   // the way the lines at those points run on
  P2 dwellAt_;
  double dwellSince_ = 0;
  bool windowing_ = false, windowDrag_ = false;
  std::string windowFor_;                   // the question a selection window was begun at
  // A line rested on, for a direction parallel to it; and a curve to be touched once the other end is known.
  struct Along { P2 at, base; double angle = 0; };
  std::optional<Along> along_;
  P2 alongAt_;
  double alongSince_ = 0;
  std::optional<Entity> touch_;
  struct Press { Id id = 0; P2 at; ImVec2 on{0, 0}; bool shift = false, down = false; } press_;   // button down on an object, or on a grip (no id)
  bool dragMove_ = false, dragCopy_ = false;  // what is picked follows the mouse
  std::set<Id> dragIds_, dragKept_;
  P2 dragFrom_;
  double altSince_ = -1;
  struct Lock { P2 o; double angle = 0; };
  std::optional<Lock> lock_;                 // Tab: the direction held
  P2 windowFrom_;
  ImVec2 windowPress_{0, 0};
  bool panning_ = false;
  Id hover_ = 0;
  std::vector<draft::Session::Hot> hot_;
  Batch marked_, preview_, hovered_;
  // A block on its way to its place is prepared once and then only moved along.
  struct Ghost { Batch batch; const void* block = nullptr; double sx = 0, sy = 0, rotation = 0, pixel = 0; P2 at; bool on = false; } ghost_;
  std::uint64_t markedKey_ = 0, hoveredKey_ = 0;
  bool openMenu_ = false;
  ImVec2 menuAt_{0, 0};
  int lastCommandCount_ = 0;
  std::uint64_t seen_ = 0;
  double active_ = 0;                        // when something last happened

  // windows
  bool layers_ = false, dsettings_ = false, dimstyle_ = false, style_ = false, linetype_ = false, units_ = false, help_ = false,
       textscr_ = false, qselect_ = false, ptype_ = false, table_ = false, plot_ = false, pagesetup_ = false, refs_ = false, viewlist_ = false,
       sysvars_ = false, center_ = false, palettes_ = false;
  bool clean_ = false;
  int ribbonTab_ = 0;
  std::string editText_, editWas_, editStart_;
  bool editSure_ = false, editFocus_ = false;
  int editAt_ = 0, editGo_ = -1;             // where the text cursor is in the text box, and where to put it
  bool editing_ = false;
  std::string layerFilter_, renaming_, renameText_;
  std::set<std::string> layerSel_;
  int styleSel_ = 0;
  std::string helpFilter_;
  std::map<std::string, std::string> fieldText_;
  std::vector<std::vector<std::string>> tableCells_;
  double tableCol_ = 30, tableRow_ = 8;
  struct Plot { std::string paper = "A3"; bool landscape = true; int what = 1; bool fit = true; double scale = 100; int style = 1; bool centre = true; double offX = 0, offY = 0; bool weights = true; draft::Box2 window; double customW = 600, customH = 400; } plotSet_;
  ak::app::SheetTemplateWindow templates_;
  std::string plotKey_;                                   // the page preview, redrawn when this changes
  std::shared_ptr<layouts::Page> plotPage_;
  bool pickPlotWindow_ = false;
  std::unique_ptr<Canvas> plotCanvas_;
  std::unique_ptr<SheetScene> plotSheet_;
  const void* plotDoc_ = nullptr;
  std::string plotSpace_;
  double autosaved_ = 0;
};

}  // namespace ak::app
