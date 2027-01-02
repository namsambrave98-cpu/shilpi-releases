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

#include <akriti/maybe.hpp>
#include <akriti/naming.hpp>
#include <akriti/plotting.hpp>
#include <akriti/types.hpp>

#include <akriti/shape.hpp>
#include <TopoDS_Shape.hxx>

#include <array>
#include <functional>
#include <akriti/objectmap.hpp>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak {

namespace steel {
struct Entity;               // steel/model.hpp
struct Project;
}

enum class GeomKind { Empty, Point, Curve, Surface, PolySurface, Solid, Mesh, Block, Light };
const char* geomKindName(GeomKind k);
GeomKind classify(const TopoDS_Shape& shape);
GeomKind classify(const Shape& shape);

struct RenderMaterial;                // materials.hpp
struct ObjectMapping;                 // mapping.hpp
struct Decal;                         // mapping.hpp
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
  Maybe<SectionStyle> section;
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
  std::map<std::string, std::string> userText;  // the page's own words, for title blocks: LayoutUserText fields read them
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
// What a hatch fills and how. The object's shape is made from this by hatching::build.
// Colours that run into one another over a hatch, in place of a pattern.
struct HatchGradient {
  enum Kind { Linear, Radial } kind = Linear;
  std::vector<std::pair<double, Color>> stops;  // 0 at `from` to 1 at `to`, in order; at least two
  Vec3 from, to{1, 0, 0};             // Radial: the centre, and a point where the last colour is reached
  double repeat = 1;                  // how many times the colours run between the two points
  bool reflect = false;               // every other run goes backwards
  bool operator==(const HatchGradient&) const = default;
};
// The curves and faces a hatch was made from: it is drawn again when they change.
struct HatchSource {
  std::vector<ObjectId> ids;          // objects, or faces of them
  std::vector<Vec3> seeds;            // points in the areas it fills
  bool cells = false;                 // the areas the curves cut out between them, not their insides
  bool operator==(const HatchSource&) const = default;
};
struct HatchFill {
  TopoDS_Shape region;                // flat faces, with holes
  Plane plane;                        // the pattern starts at its origin and turns with its x axis
  double scale = 1;                   // model mm for one mm of pattern
  double angle = 0;                   // degrees
  std::optional<Color> background;
  std::optional<HatchGradient> gradient;  // drawn over the background; the pattern is then Solid
  bool border = false;                // its outline is drawn as well
  std::optional<HatchSource> source;  // what it follows
  bool operator==(const HatchFill& o) const {
    return region.IsEqual(o.region) && plane == o.plane && scale == o.scale && angle == o.angle && background == o.background &&
           gradient == o.gradient && border == o.border && source == o.source;
  }
};

// An arrowhead at the ends of a curve.
struct CurveArrows {
  std::string start, end;             // names as in annotation::arrowNames; empty = none
  double size = 3;                    // model mm
  bool operator==(const CurveArrows&) const = default;
};

struct DraftingComponent {
  std::string linetype = "ByLayer";   // Continuous, Dashed, Hidden, Center ...
  double lineweight = -1.0;           // mm; negative means by layer
  std::string hatch;                  // hatch pattern name for closed regions; empty = none
  std::optional<HatchFill> fill;      // for hatches
  std::optional<CurveArrows> arrows;  // for curves
  bool operator==(const DraftingComponent&) const = default;
};

// How dimensions, text and leaders look: only the settings that differ from the standard
// ones are kept, by the keys listed in annotation.hpp.
struct AnnotationStyle {
  std::string name = "Default";
  std::map<std::string, std::string> set;
  bool operator==(const AnnotationStyle&) const = default;
};

// One line of text as it is drawn. align: which part of the line sits at `at`.
struct TextRun {
  std::string text;
  Vec3 at, dir{1, 0, 0};              // on the baseline; reading direction
  double height = 3.5;                // of a capital letter, model mm
  int align = 0;                      // -1 starts at `at`, 0 centred on it, 1 ends at it
  int look = 0;                       // beside the settings of the whole text: 1 bold, 2 italic, 4 underlined
  bool operator==(const TextRun&) const = default;
};
struct AnnotationFill {
  std::vector<Vec3> loop;             // a closed, simple outline
  bool mask = false;                  // drawn behind the text: `color`, or the view's own background
  std::optional<Color> color;         // empty: the object's colour
  bool operator==(const AnnotationFill&) const = default;
};

// What a point of a dimension was placed on. The point goes along when that object changes.
struct NoteTie {
  enum Kind { Vertex, Along, Centre, Crossing } kind = Vertex;  // Crossing: where two straight edges meet
  int point = 0;                      // of Annotation::points
  ObjectId object = kNoObject;
  int index = 0;                      // which vertex or edge of the object, from 1
  double t = 0;                       // Along: where on the edge, 0 to 1
  ObjectId other = kNoObject;         // Crossing: the second edge
  int otherIndex = 0;
  int parts = 0;                      // vertices and edges of the object then: with another number the index means nothing
  bool operator==(const NoteTie&) const = default;
};

// Text, dimensions and leaders. The defining points are kept so the object can be
// rebuilt (and its measurement updated) after it is moved, rotated or scaled; the
// object's shape holds its lines, built by drafting::build.
struct Annotation {
  std::string kind = "Text";          // see drafting.hpp
  std::vector<Vec3> points;           // defining points (see drafting.hpp per kind)
  Plane plane;                        // the drawing plane
  std::string text = "<>";            // "<>" stands for the measured value; %<...>% are fields
  std::string style = "Default";
  std::map<std::string, std::string> overrides;  // settings of this one, over its style's
  std::optional<Vec3> textAt;         // where the text was moved to by hand
  std::vector<ObjectId> refs;         // the objects an area, length or volume is measured from
  double measureScale = 1;            // times the measured length: a dimension on a page over a 1:10 detail says 10x
  std::vector<NoteTie> ties;          // what its points were placed on
  ObjectId through = kNoObject;       // on a page: the detail its lengths are read through
  double autoScale = 1;               // the scale in the model, where neither its style nor its own settings give one
  // Kept up to date by annotation::refresh:
  std::map<std::string, std::string> styled;     // the style's settings, so it can be rebuilt anywhere
  std::map<std::string, std::string> fields;     // what each field of the text says now
  double value = 0;                   // measured from refs
  // Filled in by drafting::build:
  double height = 3.5;                // text height in effect, model mm
  std::string display;                // the text as shown
  Vec3 textPoint;                     // centre of the first line's baseline
  Vec3 textDir{1, 0, 0};              // reading direction
  std::vector<TextRun> runs;
  std::vector<AnnotationFill> fills;  // arrowheads, dots, masks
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
  int count = 0;                 // how many the run made; 0 in files from before it was kept
  bool operator==(const HistoryRecord&) const = default;
};

// Where one use of a block sits: p' = M p + t, as three rows of four numbers.
struct BlockRef {
  int block = 0;                      // BlockDef::id
  std::array<double, 12> at{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
  bool operator==(const BlockRef&) const = default;
};

// The points of a cage along its three directions, and the degree of each (see cage.hpp).
struct CageGrid {
  int nx = 4, ny = 4, nz = 4;
  int px = 3, py = 3, pz = 3;
  bool operator==(const CageGrid&) const = default;
};
// An object bent by a control object: its shape and the control's from when they were tied.
struct CaptiveLink {
  ObjectId control = kNoObject;
  TopoDS_Shape shape, rest;
  std::optional<CageGrid> grid;       // the control's, when it is a cage
  bool local = false;                 // the pull fades out over `falloff` mm outside the control
  double falloff = 0;
  TopoDS_Shape made;                  // what the control last made of it
};

// A light in the model. Where it is, where it shines and how large it is come from its lines
// (lighting.hpp), so moving, turning and scaling it work as on any object.
struct LightSource {
  enum Kind { Point, Spot, Directional, Linear, Rectangular } kind = Point;
  bool on = true;
  Color color{255, 255, 255};
  double power = 100;                 // percent
  double reach = 2000;                // mm: at 100 % it lights things this far away as the sun does
  double hardness = 50;               // spotlights: how sharp the rim is, percent
  double shadow = 100;                // how dark its shadows are, percent
  bool operator==(const LightSource&) const = default;
};

struct SubDForm;
struct Measured;
struct Object {
  ObjectId id = kNoObject;
  Shape shape;                        // kept as numbers when it is a solid of flat faces (shape.hpp)
  FaceNames names;                    // persistent face names; edge names derive from them
  std::string name;
  LayerId layer = 0;
  std::optional<Color> color;         // empty = by layer
  std::map<std::string, std::string> userText;
  std::string material;               // render material (id), empty = by layer
  std::map<std::string, std::string> faceMaterials;  // face name -> material, for faces that differ
  std::shared_ptr<const ObjectMapping> mapping;      // texture frame and mapping channels; follows the shape
  std::shared_ptr<const std::vector<Decal>> decals;  // pictures stuck on, the last on top; they follow the shape too
  std::vector<std::string> groups;    // group names, innermost first; picking one member picks the outermost group
  std::uint8_t hidden = 0;            // 0 shown, 1 hidden (Hide), 2 hidden by Isolate
  std::uint8_t locked = 0;            // 0 free, 1 locked (Lock), 2 locked by IsolateLock: seen and snapped to, not picked
  Maybe<HistoryRecord> history;  // made with history on: remade when its inputs change
  Maybe<DraftingComponent> drafting;
  Maybe<Annotation> annotation;
  Maybe<BimComponent> bim;
  Maybe<ParametricComponent> parametric;
  PlotAttributes plot;                // linetype, print colour and width, section style
  int isocurves = 0;                  // lines along a surface in the views: 0 none, else Rhino's density
  std::string displayQuality;         // how finely it is drawn (tessellate.hpp); empty = as the file says
  bool castsShadows = true;           // in Rendered views and Render
  bool receivesShadows = true;
  LayoutId space = 0;                 // 0 = in the model, else on this layout's page
  Maybe<DetailView> detail;   // a detail on a layout
  Maybe<ClipOptions> clip;    // a clipping plane's settings; empty = cuts everything everywhere
  Maybe<BlockRef> block;      // one use of a block; `shape` is then all of it together (see blocks.hpp)
  Maybe<CageGrid> cage;       // a cage: a lattice of points to bend other objects with
  std::shared_ptr<const CaptiveLink> captive;  // bent by a control object
  Maybe<LightSource> light;
  std::shared_ptr<const SubDForm> subd;        // the cage of a SubD, whose smooth surface is `shape` (subd.hpp)
  std::shared_ptr<const steel::Entity> steel;  // Structural mode: its numbers; `shape` is made from them
  std::uint64_t revision = 0;         // set by the document; changes whenever the object changes
  mutable std::shared_ptr<const Measured> measured;  // what measure::... worked out for this shape already

  GeomKind kind() const { return block ? GeomKind::Block : light ? GeomKind::Light : classify(shape); }
};

using ObjectPtr = std::shared_ptr<const Object>;
using ObjectMap = PieceMap<ObjectId, ObjectPtr>;

// A block: objects kept once and used in many places. They are stored about the base point,
// which is the origin here. They may be uses of other blocks.
struct BlockDef {
  int id = 0;
  std::string name, description, url;
  std::string file;                   // read from this file and brought up to date from it; empty = the document's own
  bool reference = false;             // a linked file whose layers are kept locked under one of its own (LayerStyle=Reference)
  std::vector<ObjectPtr> objects;
};
using BlockPtr = std::shared_ptr<const BlockDef>;
// A block being edited in place (BlockEdit): its use is taken out and its members lie in the model.
struct BlockEditing {
  int block = 0;
  ObjectPtr use;
  std::vector<ObjectId> members;
  ObjectId first = 0;                 // objects made from here on belong to the block too
  std::vector<ObjectId> left;         // taken out of the block while editing (RemoveFromBlock)
};

class Document {
 public:
  struct State {
    ObjectMap objects;
    std::vector<Layer> layers;
    LayerId currentLayer = 0;
    LengthUnit units = LengthUnit::Millimetre;
    double absoluteTolerance = 0.001;  // mm, used for joins, snaps and exports
    std::map<std::string, std::string> notes;  // document-level user text
    std::vector<MaterialPtr> materials;        // render materials, in panel order
    std::map<std::string, std::shared_ptr<const std::string>> pictures;  // texture image files kept in the document
    std::map<std::string, std::string> pictureFiles;   // where they were read from, by the same names
    std::vector<Layout> layouts;       // in page order
    std::vector<Linetype> linetypes;   // the document's own, beside the standard ones
    std::vector<HatchPattern> hatches; // likewise
    std::vector<LayerState> layerStates;
    std::vector<BlockPtr> blocks;      // sorted by name in lists, not here
    std::optional<BlockEditing> blockEdit;
    double linetypeScale = 1;          // model views: model mm per mm of pattern
    double hatchScale = 1;             // model views: likewise for section hatches
    double defaultPrintWidth = 0.25;   // mm, what "Default" prints as
    std::vector<AnnotationStyle> annotationStyles;  // the document's; "Default" is always there
    std::string annotationStyle = "Default";        // for new dimensions and text
    std::shared_ptr<const steel::Project> steel;     // numbering, drawings and settings (steel/model.hpp)
  };

  Document();

  // ---- reading
  const State& state() const { return state_; }
  // The model as it stood before the step under way; the model itself when there is none.
  const State& committed() const { return txDepth_ > 0 ? txStart_ : state_; }
  ObjectPtr get(ObjectId id) const;
  std::vector<ObjectId> objectIds() const;
  std::size_t objectCount() const { return state_.objects.size(); }
  const Layer* layer(LayerId id) const;
  const Layer* layerByName(const std::string& name) const;  // "Parent::Child", or a short name
  const Layer* layerAt(const std::string& path) const;   // only by its full path ("Parent::Child")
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
  // The few objects with more to them than a shape on a layer (text, dimensions, arrows, hatches, blocks,
  // clipping planes, lights, details), in order: for what is looked through at every picture.
  std::shared_ptr<const std::vector<ObjectPtr>> special() const;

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
  // Stand for a whole model at once, as it is: one step that can't be undone, and nothing is worked out again.
  void stand(State whole);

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
  // Tells the undo step that lies on top from every other one; 0 when there is none. Later steps have
  // higher numbers, and a step keeps its number through undo and redo.
  std::uint64_t undoStamp() const { return undo_.empty() ? 0 : undo_.back().stamp; }
  std::uint64_t redoStamp() const { return redo_.empty() ? 0 : redo_.back().stamp; }
  bool undo();
  // Put these objects back as they were before their own last change. Returns how many changed.
  std::size_t undoObjects(const std::set<ObjectId>& ids);
  bool redo();
  void clearUndo() { undo_.clear(), redo_.clear(); }
  void setUndoLimit(std::size_t n) { undoLimit_ = n; }

  // ---- selection (not part of undo)
  const std::set<ObjectId>& selection() const { return selection_; }
  // The same objects in the order they were picked (Loft, Join and Split depend on it).
  std::vector<ObjectId> selectionInOrder() const;
  void select(ObjectId id, bool on = true);
  void selectOnly(const std::vector<ObjectId>& ids);
  void clearSelection();
  // The selection before the last time it was replaced or cleared (SelPrev).
  const std::set<ObjectId>& previousSelection() const { return prevSelection_; }
  void rememberSelection();   // what is selected now is what SelPrev brings back
  // Objects the last finished command made (SelLast, and "last" when typing objects).
  const std::vector<ObjectId>& lastCreated() const { return lastCreated_; }
  void setLastCreated(std::vector<ObjectId> ids) { lastCreated_ = std::move(ids); }
  // What the last command that changed anything made or changed (SelLast): take a mark before it, note after it.
  std::uint64_t revisionMark() const { return revision_; }
  void noteChanged(std::uint64_t mark);
  const std::vector<ObjectId>& lastChanged() const { return lastChanged_; }

  // These objects and the rest of their groups: those given first, in order. Members that cannot
  // be picked (hidden, locked) are left out.
  std::vector<ObjectId> withGroups(const std::vector<ObjectId>& ids) const;

  // Look from somewhere else for a moment: nothing changes and nothing is deselected. Put it back after.
  void peekView(const ViewContext& v) { view_ = v; }

  // Increases on every change to objects, layers or selection. Views poll it.
  // Two documents never give the same number, so it also tells one document from the next.
  std::uint64_t changeCounter() const { return changeCounter_; }
  // Increases only when what is kept in the file changes: not on selecting or looking.
  std::uint64_t contentCounter() const { return contentCounter_; }
  // The BIM model this file holds (a Lapin project, as bytes), or null. It has its own undo in the
  // BIM screen, so it is not part of this document's undo steps.
  const std::shared_ptr<const std::string>& bimModel() const { return bim_; }
  void setBimModel(std::string bytes);  // empty removes it
  // The exception, for a step that changes both (SendToLapin): called inside a transaction before the
  // model is set, undo and redo of that step carry the model too, unless it has been changed since.
  void keepBimModelInStep();
  // Increases on every undo and redo.
  std::uint64_t restoreCounter() const { return restoreCounter_; }
  // Objects added in the open transaction that were made from another: its revision, and the number it
  // had (kNoObject when whoever added it had cleared that).
  struct Copied {
    std::uint64_t revision;
    ObjectId id, was;
  };
  const std::vector<Copied>& copies() const { return copies_; }
  bool isElsewhere(std::uint64_t revision) const { return revision >> 36 != revision_ >> 36; }  // of an object of another document
  // Called after every committed change, undo or redo.
  void onChanged(std::function<void()> cb) { listeners_.push_back(std::move(cb)); }

  // A short summary such as "3 solids, 2 curves on 4 layers".
  std::string summary() const;  // counted again only after a change

 private:
  struct BimSwap {
    std::shared_ptr<const std::string> to, from;  // put `to` back when the model still is `from`
  };
  struct Step {
    std::string label;
    State before;
    std::optional<BimSwap> bim{};
    std::uint64_t stamp = 0;
  };
  void swapBim(Step& taken, Step& other);
  struct AutoTx;
  void followUp();                    // what depends on objects changed in the innermost transaction
  void touch();
  void notify();
  std::uint64_t nextRevision() { return ++revision_; }
  static std::uint64_t freshCounter();

  State state_;
  ViewContext view_;
  State txStart_;
  std::string txLabel_;
  int txDepth_ = 0;
  std::vector<std::pair<State, bool>> txNested_;  // state and dirty flag where each inner transaction began
  bool txDirty_ = false;
  bool following_ = false;                        // dimensions and hatches are being brought up to date
  std::vector<Copied> copies_;
  std::vector<Step> undo_;
  std::vector<Step> redo_;
  std::size_t undoLimit_ = 500;
  std::uint64_t stamps_ = 0;
  std::set<ObjectId> selection_;
  std::map<ObjectId, std::uint64_t> pickedWhen_;  // for each selected object; ids no longer selected may linger
  std::uint64_t pickStamp_ = 0;
  std::set<ObjectId> prevSelection_;
  std::vector<ObjectId> lastCreated_, lastChanged_;
  ObjectId nextId_ = 1;
  LayerId nextLayerId_ = 1;
  std::uint64_t revision_ = freshCounter();   // no two documents give an object the same revision
  std::uint64_t changeCounter_ = freshCounter();
  std::uint64_t contentCounter_ = freshCounter();
  std::shared_ptr<const std::string> bim_;
  std::optional<std::shared_ptr<const std::string>> txBim_;  // set by keepBimModelInStep
  std::uint64_t restoreCounter_ = 0;
  mutable std::pair<std::uint64_t, std::string> summary_{0, {}};
  mutable ObjectMap specialOf_;                          // the objects special_ was gathered from
  mutable std::shared_ptr<const std::vector<ObjectPtr>> special_;
  std::vector<std::function<void()>> listeners_;
};

// The size of an object, worked out once and kept with it for as long as its shape stays. What is
// asked for at every picture (extents, properties, the gumball) must come from here.
namespace measure {
BBox box(const Object& o);        // quick, may be a little large
BBox exactBox(const Object& o);
double volume(const Object& o);   // mm3
double area(const Object& o);
double length(const Object& o);
const std::string describe(const Object& o);
int faces(const Object& o);       // how much work volume and area are
bool known(const Object& o);      // volume and area are worked out already
}  // namespace measure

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
