// Akriti core: the unified document shared by the Draft, Model and BIM personas.
//
// Every object is an entity carrying components. Geometry is always present
// (an OpenCASCADE shape); drafting, BIM and parametric data are optional
// components. Switching persona never converts the document; each persona just
// reads the components it cares about.
//
// Undo works by snapshots. Objects are immutable once stored (shared_ptr to
// const), and OpenCASCADE shapes share their underlying data, so a snapshot
// costs one map copy, not a geometry copy.
#pragma once

#include <akriti/naming.hpp>
#include <akriti/plotting.hpp>
#include <akriti/types.hpp>

#include <TopoDS_Shape.hxx>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak {

enum class GeomKind { Empty, Point, Curve, Surface, PolySurface, Solid, Mesh };
const char* geomKindName(GeomKind k);
GeomKind classify(const TopoDS_Shape& shape);

struct RenderMaterial;                // materials.hpp
struct ObjectMapping;                 // mapping.hpp
using MaterialPtr = std::shared_ptr<const RenderMaterial>;

// `visible` and `locked` are the layer's own switches. A sublayer is seen only while
// every layer above it is on too, and it keeps its own switch meanwhile
// (Document::layerVisible, layerLocked).
struct Layer {
  LayerId id = 0;
  std::string name;                   // short name; Document::layerPath gives "Parent::Child"
  Color color{};
  bool visible = true;
  bool locked = false;
  LayerId parent = kNoLayer;
  bool expanded = true;               // sublayers shown in the panel
  std::string material;               // render material, empty = none
  std::string linetype = kContinuous;
  Color printColor{0, 0, 0};
  double printWidth = 0;              // mm; 0 = default, kNoPrint = not printed
  std::optional<SectionStyle> section;
  bool modelOn = true;                // seen in model views (while on)
  bool newDetailOn = true;            // seen in details made from now on
  bool operator==(const Layer&) const = default;
};

// A layer as it looks from one place (a model view, a page or a detail), with its
// parents and any per-layout or per-detail settings worked in.
struct LayerLook {
  bool visible = true;
  bool locked = false;
  Color color{};
  Color printColor{0, 0, 0};
  double printWidth = 0;
  const Layer* layer = nullptr;
};

// A saved set of layer settings (Layer State Manager). `look` holds the settings of the
// layout or detail it was saved from, if any.
struct LayerState {
  std::string name;
  std::vector<Layer> layers;
  LayerId current = 0;
  LayerOverrides look;
  bool operator==(const LayerState&) const = default;
};

// A page to print: its size and margins, and what it changes about layers for the objects
// drawn on the page itself. Objects on it have Object::space set to its id; details are
// such objects too. Page coordinates are mm from the lower left corner.
struct Layout {
  LayoutId id = 0;
  std::string name;
  double width = 420, height = 297;
  double marginLeft = 0, marginRight = 0, marginTop = 0, marginBottom = 0;
  std::string printer;
  LayerOverrides layers;
  bool operator==(const Layout&) const = default;
};

// A detail: a window on a page through which the model is seen. The object's shape is its
// frame (a rectangle on the page); this is the view inside it.
struct DetailView {
  std::string title;
  std::string kind = "Top";           // Top, Bottom, Front, Back, Right, Left or Perspective (a turned view)
  Vec3 target;                        // model point in the middle of the frame
  double distance = 1000;             // eye to target
  double yaw = -60, pitch = 30, roll = 0;  // degrees; yaw and pitch only for Perspective, roll for every view
  double fov = 35;
  bool parallel = true;               // false only for a true perspective
  double scale = 10;                  // model mm for one mm of paper (1:scale), parallel views only
  bool locked = false;                // no pan, zoom or turn inside it
  std::string display = "Wireframe";  // Wireframe, Hidden, Technical, Shaded, Ghosted, Rendered
  LayerOverrides layers;
  std::set<ObjectId> hidden;          // objects hidden in this detail only
  std::optional<std::set<ObjectId>> clipping;  // clipping planes that cut this detail; empty = those that are on
  bool isParallel() const { return parallel || kind != "Perspective"; }
  bool operator==(const DetailView&) const = default;
};

// What a clipping plane cuts, beside the plane itself.
struct ClipOptions {
  bool deep = false;                  // only `depth` mm behind the plane stays; 0 leaves the cut alone
  double depth = 0;
  enum class Cuts { All, Include, Exclude } cuts = Cuts::All;  // everything, only what is listed, all but that
  std::set<ObjectId> objects;
  std::set<LayerId> layers;
  std::optional<std::set<int>> panes; // the model views it cuts; empty = every view, details too
  enum class Label { None, Dot, Text } label = Label::None;
  bool operator==(const ClipOptions&) const = default;
};

// Draft persona data: how the object prints on a sheet.
struct DraftingComponent {
  std::string linetype = "ByLayer";   // Continuous, Dashed, Hidden, Center ...
  double lineweight = -1.0;           // mm; negative means by layer
  std::string hatch;                  // hatch pattern name for closed regions; empty = none
  bool operator==(const DraftingComponent&) const = default;
};

// Text, dimensions and leaders. The defining points are kept so the object can be
// rebuilt (and its measurement updated) after it is moved, rotated or scaled; the
// object's shape holds the lines and arrowheads, built by drafting::build.
struct Annotation {
  std::string kind = "Text";          // Text, Linear, Aligned, Radius, Diameter, Angle, Leader
  std::vector<Vec3> points;           // defining points (see drafting.hpp per kind)
  Plane plane;                        // the drawing plane
  std::string text = "<>";            // "<>" stands for the measured value
  double height = 3.5;                // text height, mm on the sheet / model
  double measureScale = 1;            // times the measured length: a dimension on a page over a 1:10 detail says 10x
  // Filled in by drafting::build:
  std::string display;                // the text as shown
  Vec3 textPoint;                     // centre of the text baseline
  Vec3 textDir{1, 0, 0};              // reading direction
  bool operator==(const Annotation&) const = default;
};

// BIM persona data: IFC semantics. Only exchange and schedules for now.
struct BimComponent {
  std::string ifcClass = "IfcBuildingElementProxy";
  std::string globalId;               // IFC GUID, assigned on first export
  std::string level;                  // storey name
  std::string material;
  std::map<std::string, std::string> properties;
  bool operator==(const BimComponent&) const = default;
};

// Parametric data: which node in the graph produced this object.
struct ParametricComponent {
  std::uint64_t nodeId = 0;
  bool operator==(const ParametricComponent&) const = default;
};

// History: how an object was made, so it can be made again when its inputs change.
// The command's answers are kept as plain values (points, numbers, text, object ids).
struct HistoryValue {
  enum Kind { None, Point, Number, Text, Objects, Points } kind = None;
  std::vector<double> nums;      // a point (3), a number (1), or points (3 each)
  std::vector<ObjectId> ids;     // objects, edges (#n.eK) and faces as encoded ids
  std::string text;
  bool operator==(const HistoryValue&) const = default;
};
struct HistoryRecord {
  std::string command;
  Plane cplane;
  std::vector<HistoryValue> values;
  std::uint64_t group = 0;       // the objects one run of the command made share a group
  int index = 0;                 // this object's place among them
  bool operator==(const HistoryRecord&) const = default;
};

struct Object {
  ObjectId id = kNoObject;
  TopoDS_Shape shape;
  FaceNames names;                    // persistent face names; edge names derive from them
  std::string name;
  LayerId layer = 0;
  std::optional<Color> color;         // empty = by layer
  std::map<std::string, std::string> userText;
  std::string material;               // render material (id), empty = by layer
  std::map<std::string, std::string> faceMaterials;  // face name -> material, for faces that differ
  std::shared_ptr<const ObjectMapping> mapping;      // texture frame and mapping channels; follows the shape
  std::vector<std::string> groups;    // group names, innermost first; picking one member picks the outermost group
  std::uint8_t hidden = 0;            // 0 shown, 1 hidden (Hide), 2 hidden by Isolate
  std::uint8_t locked = 0;            // 0 free, 1 locked (Lock), 2 locked by IsolateLock: seen and snapped to, not picked
  std::optional<HistoryRecord> history;  // made with history on: remade when its inputs change
  std::optional<DraftingComponent> drafting;
  std::optional<Annotation> annotation;
  std::optional<BimComponent> bim;
  std::optional<ParametricComponent> parametric;
  PlotAttributes plot;                // linetype, print colour and width, section style
  LayoutId space = 0;                 // 0 = in the model, else on this layout's page
  std::optional<DetailView> detail;   // a detail on a layout
  std::optional<ClipOptions> clip;    // a clipping plane's settings; empty = cuts everything everywhere
  std::uint64_t revision = 0;         // set by the document; changes whenever the object changes

  GeomKind kind() const { return classify(shape); }
};

using ObjectPtr = std::shared_ptr<const Object>;

class Document {
 public:
  struct State {
    std::map<ObjectId, ObjectPtr> objects;
    std::vector<Layer> layers;
    LayerId currentLayer = 0;
    LengthUnit units = LengthUnit::Millimetre;
    double absoluteTolerance = 0.001;  // mm, used for joins, snaps and exports
    std::map<std::string, std::string> notes;  // document-level user text
    std::vector<MaterialPtr> materials;        // render materials, in panel order
    std::map<std::string, std::shared_ptr<const std::string>> pictures;  // texture image files kept in the document
    std::vector<Layout> layouts;       // in page order
    std::vector<Linetype> linetypes;   // the document's own, beside the standard ones
    std::vector<HatchPattern> hatches; // likewise
    std::vector<LayerState> layerStates;
    double linetypeScale = 1;          // model views: model mm per mm of pattern
    double hatchScale = 1;             // model views: likewise for section hatches
    double defaultPrintWidth = 0.25;   // mm, what "Default" prints as
  };

  Document();

  // ---- reading
  const State& state() const { return state_; }
  ObjectPtr get(ObjectId id) const;
  std::vector<ObjectId> objectIds() const;
  std::size_t objectCount() const { return state_.objects.size(); }
  const Layer* layer(LayerId id) const;
  const Layer* layerByName(const std::string& name) const;  // "Parent::Child", or a short name
  std::string layerPath(LayerId id) const;          // "Parent::Child"
  std::vector<LayerId> sublayers(LayerId id, bool all = false) const;  // direct ones, or every one below
  // Every layer as seen from `view`.
  std::map<LayerId, LayerLook> layerLooks(const ViewContext& view) const;
  LayerLook layerLook(LayerId id, const ViewContext& view) const;
  bool layerVisible(LayerId id) const { return layerLook(id, view_).visible; }
  bool layerLocked(LayerId id) const;
  const Layout* layout(LayoutId id) const;
  const Linetype* linetype(const std::string& name) const;   // standard or the document's own; null if unknown
  const HatchPattern* hatch(const std::string& name) const;

  // The place being worked in: commands see, pick and make objects there. It is not part
  // of undo; the app sets it when a layout is opened or a detail is entered.
  const ViewContext& view() const { return view_; }
  void setView(const ViewContext& v);

  Color displayColor(const Object& o) const { return displayColor(o, view_); }
  Color displayColor(const Object& o, const ViewContext& view) const;
  Color printColor(const Object& o, const ViewContext& view) const;
  double printWidth(const Object& o, const ViewContext& view) const;  // mm, or kNoPrint; Default worked out
  const Linetype& linetypeOf(const Object& o) const;
  // The style an object is cut with: its own, its layer's or the plane's; null = none set.
  const SectionStyle* sectionStyle(const Object& o, const Object* clippingPlane = nullptr) const;
  // In the space being worked in, its layer is on there and it is not hidden.
  bool isVisible(const Object& o) const { return isVisible(o, view_); }
  bool isVisible(const Object& o, const ViewContext& view) const;
  bool isLocked(const Object& o) const;             // it or its layer is locked
  bool isSelectable(const Object& o) const { return isVisible(o) && !isLocked(o); }
  BBox boundingBox(bool visibleOnly = true) const;

  // ---- editing (outside a transaction each call becomes its own undo step)
  ObjectId add(Object obj);
  ObjectId addShape(const TopoDS_Shape& shape, const FaceNames& names = {});
  void replace(ObjectId id, Object obj);
  void replaceShape(ObjectId id, const TopoDS_Shape& shape, const FaceNames& names);
  bool remove(ObjectId id);
  void clear();

  // "Parent::Child" makes the parents too. Returns the layer if it is there already.
  LayerId addLayer(const std::string& name, Color color = {});
  void setLayer(const Layer& layer);
  void setCurrentLayer(LayerId id);
  void setUnits(LengthUnit u);
  void setNote(const std::string& key, const std::string& value);
  void removeNote(const std::string& key);
  // Change the material table and pictures directly, as one undo step (see materials.hpp).
  void editMaterials(const std::string& label, const std::function<void(State&)>& f);
  // Change layers, layouts, linetypes and settings directly, as one undo step.
  void editState(const std::string& label, const std::function<void(State&)>& f);

  // ---- transactions and undo
  void begin(const std::string& label);
  void commit();
  // Commits without an undo step of its own: for results that follow from something else
  // (live geometry from a linked program). Undo takes them back with the step before them.
  void commitQuiet();
  void rollback();
  bool inTransaction() const { return txDepth_ > 0; }
  // Objects added, changed or removed since the innermost open transaction began.
  std::set<ObjectId> changedInTransaction() const;
  bool canUndo() const { return !undo_.empty(); }
  bool canRedo() const { return !redo_.empty(); }
  std::string undoLabel() const { return undo_.empty() ? "" : undo_.back().label; }
  std::string redoLabel() const { return redo_.empty() ? "" : redo_.back().label; }
  bool undo();
  bool redo();
  void setUndoLimit(std::size_t n) { undoLimit_ = n; }

  // ---- selection (not part of undo)
  const std::set<ObjectId>& selection() const { return selection_; }
  void select(ObjectId id, bool on = true);
  void selectOnly(const std::vector<ObjectId>& ids);
  void clearSelection();
  // The selection before the last time it was replaced or cleared (SelPrev).
  const std::set<ObjectId>& previousSelection() const { return prevSelection_; }
  // Objects the last finished command made (SelLast, and "last" when typing objects).
  const std::vector<ObjectId>& lastCreated() const { return lastCreated_; }
  void setLastCreated(std::vector<ObjectId> ids) { lastCreated_ = std::move(ids); }

  // Increases on every change to objects, layers or selection. Views poll it.
  std::uint64_t changeCounter() const { return changeCounter_; }
  // Increases on every undo and redo.
  std::uint64_t restoreCounter() const { return restoreCounter_; }
  // Called after every committed change, undo or redo.
  void onChanged(std::function<void()> cb) { listeners_.push_back(std::move(cb)); }

  // A short summary such as "3 solids, 2 curves on 4 layers".
  std::string summary() const;

 private:
  struct Step {
    std::string label;
    State before;
  };
  struct AutoTx;
  void touch();
  void notify();
  std::uint64_t nextRevision() { return ++revision_; }

  State state_;
  ViewContext view_;
  State txStart_;
  std::string txLabel_;
  int txDepth_ = 0;
  std::vector<std::pair<State, bool>> txNested_;  // state and dirty flag where each inner transaction began
  bool txDirty_ = false;
  std::vector<Step> undo_;
  std::vector<Step> redo_;
  std::size_t undoLimit_ = 500;
  std::set<ObjectId> selection_;
  std::set<ObjectId> prevSelection_;
  std::vector<ObjectId> lastCreated_;
  ObjectId nextId_ = 1;
  LayerId nextLayerId_ = 1;
  std::uint64_t revision_ = 0;
  std::uint64_t changeCounter_ = 0;
  std::uint64_t restoreCounter_ = 0;
  std::vector<std::function<void()>> listeners_;
};

// RAII helper: commits on scope exit unless an exception is in flight.
class Transaction {
 public:
  Transaction(Document& doc, const std::string& label) : doc_(doc) { doc_.begin(label); }
  ~Transaction();
  Transaction(const Transaction&) = delete;
  Transaction& operator=(const Transaction&) = delete;
  void cancel() { cancelled_ = true; }

 private:
  Document& doc_;
  bool cancelled_ = false;
  int uncaught_ = std::uncaught_exceptions();
};

}  // namespace ak
