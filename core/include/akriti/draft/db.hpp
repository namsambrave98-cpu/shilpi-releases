// Akriti drafting: the drawing as the drafting commands see it.
//
// `Db` is an interface so the same commands run on the app's document and on
// the small in-memory drawing the tests use.
#pragma once

#include <akriti/draft/box_tree.hpp>
#include <akriti/draft/entity.hpp>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ak::draft {

using Id = std::uint64_t;

struct LayerDef {
  std::string name = "0";
  int color = 7;
  std::optional<std::uint32_t> trueColor;
  std::string linetype = "Continuous";
  int lineweight = kLwDefault;
  bool on = true, frozen = false, locked = false, plot = true;
  int transparency = 0;                 // percent
  std::string description;
  bool operator==(const LayerDef&) const = default;
};

struct LinetypeDef {
  std::string name = "Continuous", description;
  std::vector<double> dashes;           // drawing units: + dash, - gap, 0 dot
  bool operator==(const LinetypeDef&) const = default;
};

struct TextStyleDef {
  std::string name = "Standard", font = "Arial";
  double height = 0;                    // 0 = ask each time
  double widthFactor = 1, oblique = 0;
  bool operator==(const TextStyleDef&) const = default;
};

struct DimStyleDef {
  // What a DWG has numbers for, as it writes them. Every setting goes by the names of the 3D side
  // through dimSettings and setDimSetting (note.hpp); a new style looks like the standard one there.
  std::string name = "Default", textStyle = "Standard";
  double scale = 1;                     // overall scale, multiplies every size below
  double arrow = 3, text = 3.5, gap = 1.2, extOffset = 1.4, extBeyond = 1.75;
  double lfac = 1;                      // measurement scale
  double baseline = 8;                  // spacing of baseline dimensions
  int units = 2;                        // 1 scientific, 2 decimal, 3 engineering, 4 architectural, 5 fractional
  int precision = 1;
  std::string prefix, suffix;
  std::string arrowType = "Triangle";   // the first arrow, by its name in annotation::arrowNames
  bool textAbove = true, textAligned = true;
  bool zeroTrail = false;               // show trailing zeros
  std::map<std::string, std::string> more;   // the other settings, only where they differ
  std::string came;                     // the numbers as a DWG had them, so that those nobody changed go back exactly
  bool operator==(const DimStyleDef&) const = default;
};

struct BlockDef {
  std::string name;
  P2 base;
  std::vector<Entity> entities;
  std::string description;
  // A block whose contents are another drawing. They are read again each time and never saved here.
  std::string path;                     // as written in the file, "" for ordinary blocks
  bool overlay = false, unloaded = false;
  std::string units;                    // what one unit is in that drawing ("Inches"); "" for ordinary blocks. Read with it, not saved here.
  bool operator==(const BlockDef&) const = default;
};

// Where typed coordinates count from, and which way X runs.
struct UcsDef {
  std::string name;
  P2 origin;
  double angle = 0;
  P2 world(P2 p) const { return Xform::move(origin)(Xform::rotate({}, angle)(p)); }
  P2 local(P2 p) const { return Xform::rotate({}, -angle)(p - origin); }
  bool plain() const { return angle == 0 && origin == P2{}; }
  bool operator==(const UcsDef&) const = default;
};
struct ViewDef {
  std::string name, space;
  P2 center;
  double width = 1, height = 1, angle = 0;
  bool operator==(const ViewDef&) const = default;
};
// The lines a double line is made of, as offsets from the path for a scale of 1.
struct MlineStyleDef {
  std::string name = "STANDARD", description;
  struct Line { double offset = 0.5; int color = kByLayer; std::string linetype = "ByLayer"; bool operator==(const Line&) const = default; };
  std::vector<Line> lines{{0.5, kByLayer, "ByLayer"}, {-0.5, kByLayer, "ByLayer"}};
  bool caps = false;                    // close both ends
  bool operator==(const MlineStyleDef&) const = default;
};

// A paper sheet, its size in millimetres. Its objects are the ones whose `space` is its name.
struct LayoutDef {
  std::string name = "Layout1";
  double width = 420, height = 297;
  double margin = 5;
  std::string paper = "A3";
  std::string plotStyle = "Colour";     // Colour, Monochrome, Grey
  double unit = 1;                      // millimetres in one paper unit (25.4 when the sheet is drawn in inches)
  double ox = 0, oy = 0;                // where the lower left corner of the sheet lies, paper units
  Box2 sheet(double inset = 0) const {  // the sheet in paper units, less a border in millimetres
    return {{ox + inset / unit, oy + inset / unit}, {ox + (width - inset) / unit, oy + (height - inset) / unit}};
  }
  bool operator==(const LayoutDef&) const = default;
};

// A rule objects keep, see constrain.hpp. Sizes also have a name and what they are worth, a number or a sum of others.
struct Constraint {
  std::string kind;                                      // "Parallel", "Linear" ...
  struct Ref { Id id = 0; int part = -1; bool operator==(const Ref&) const = default; };
  std::vector<Ref> at;
  std::string name, worth;
  double value = 0;
  P2 where;                                              // where a size is written
  std::vector<double> extra;                             // Fix: the places kept. Angle: which way round
  bool operator==(const Constraint&) const = default;
};
struct Parameter {
  std::string name, worth;
  double value = 0;
  bool operator==(const Parameter&) const = default;
};

// The block open for editing in place (REFEDIT). Its parts lie in the drawing in the group kOpenBlock, and the insert
// they came out of is not shown. Kept with the tables so that Undo takes all of it back together; never saved.
struct OpenBlock {
  std::string name;
  Id ref = 0;
  P2 at;
  double rotation = 0, sx = 1, sy = 1;
  explicit operator bool() const { return ref != 0; }
};
inline const std::string kOpenBlock = "*refedit";

struct Tables {
  std::vector<LayerDef> layers{LayerDef{}};
  std::vector<LinetypeDef> linetypes;
  std::vector<TextStyleDef> textStyles{TextStyleDef{}};
  std::vector<DimStyleDef> dimStyles{DimStyleDef{}};
  std::map<std::string, std::shared_ptr<const BlockDef>> blocks;
  // Settings for new objects.
  Props current;
  std::string textStyle = "Standard", dimStyle = "Default";
  double textHeight = 2.5;
  double ltscale = 1;
  // Units: how lengths and angles are shown.
  int lunits = 2, luprec = 4, aunits = 0, auprec = 0;
  std::string insunits = "Millimeters";
  bool tableObjects = false;                             // tables go into a DWG as table objects, not as lines and text (TABLEOBJECTS)
  bool metric = false;                                   // which sizes hatch patterns use (MEASUREMENT)
  int pointMode = 0;                                     // how POINT objects show (PDMODE)
  double pointSize = 0;                                  // 0 = 5% of the screen (PDSIZE)
  std::vector<LayoutDef> layouts;
  UcsDef ucs;                                            // the current one; its name is empty when it was not saved
  std::vector<UcsDef> ucss;
  std::vector<ViewDef> views;
  std::map<std::string, std::vector<LayerDef>> layerStates;
  std::vector<MlineStyleDef> mlineStyles{MlineStyleDef{}};
  std::string mlineStyle = "STANDARD";
  std::string leaderStyle;                               // dimension style leaders use; "" = the current one
  std::vector<Constraint> constraints;                   // between the objects of this drawing only
  std::vector<Parameter> parameters;
  OpenBlock open;
  P2 limLo, limHi{420, 297};
  std::uint64_t stamp = 0;                               // set by the drawing that holds them: the same stamp, the same tables

  Tables();
  LayerDef* layer(const std::string& name);
  const LayerDef* layer(const std::string& name) const;
  const LinetypeDef* linetype(const std::string& name) const;
  const TextStyleDef* textStyleDef(const std::string& name) const;
  const DimStyleDef& dimStyleDef(const std::string& name) const;
  const BlockDef* block(const std::string& name) const;
};
std::vector<LinetypeDef> standardLinetypes(bool metric);

std::uint32_t indexColor(int aci);                     // 0xRRGGBB for a colour index
std::string colorName(const Props& p);                 // "ByLayer", "red", "30", "12,34,56"
bool parseColor(const std::string& s, int& index, std::optional<std::uint32_t>& rgb);

bool sameName(const std::string& a, const std::string& b);  // names ignore case
std::string lower(std::string s);

class Db {
 public:
  virtual ~Db() = default;
  virtual const Entity* get(Id id) const = 0;
  virtual Id add(Entity e) = 0;
  virtual void set(Id id, Entity e) = 0;
  virtual void erase(Id id) = 0;
  virtual const std::vector<Id>& order() const = 0;     // back to front
  virtual void setOrder(std::vector<Id> ids) = 0;
  virtual const Tables& tables() const = 0;
  virtual void setTables(Tables t) = 0;
  virtual const Box2& box(Id id) const = 0;             // cached bounds, blocks included
  // The bounds of everything in the current space, in order, one after the other in memory: looked
  // through at every move of the mouse. Empty when there is no such list.
  virtual const std::vector<std::pair<Box2, Id>>* boxes() const { return nullptr; }
  // The objects of the current space whose bounds overlap `b`, in order, found without looking at all of them.
  // False when there is no way to: few objects, or a list that is still changing a lot.
  virtual bool lookUp(const Box2& b, std::vector<Id>& out) const { return (void)b, (void)out, false; }
  virtual void begin(const std::string& label) = 0;
  virtual void commit() = 0;
  virtual void rollback() = 0;
  virtual bool undo() = 0;
  virtual bool redo() = 0;

  std::vector<std::pair<Id, Id>> copies;                // what the running command copied to what, so that rules come along
  std::set<Id> hidden;                                  // by HIDEOBJECTS; not saved, not undone

  // Helpers built on the above.
  bool away(Id id) const { return hidden.count(id) || (tables().open && tables().open.ref == id); }   // not shown, whatever its layer says
  bool visible(Id id) const;                            // layer on and thawed
  bool editable(Id id) const;                           // visible and on an unlocked layer
  std::vector<Id> inBox(const Box2& b) const;           // visible objects near a box
  std::vector<Id> withGroups(const std::vector<Id>& ids) const;
};

// From a block's own coordinates to where an insert puts it.
Xform insertMatrix(const Entity& insert, const BlockDef& b);
// What a clipped insert is cut to, in the drawing; empty when it is not clipped.
std::vector<P2> clipPolygon(const Entity& insert, const Tables& t);
// Make another drawing's model the contents of block `name`. Its layers, blocks and styles come along as "name|...".
// Layers already here under those names keep the settings they have here.
void attachDrawing(Tables& into, const std::string& name, const Tables& from, const std::vector<Entity>& contents);
// Turn such a block into an ordinary one: "name|x" becomes "name$0$x".
void bindDrawing(Tables& t, std::vector<Entity*> drawn, const std::string& name);
bool fromXref(const std::string& name);                 // "plan|walls"
// Bounds with block contents.
Box2 boundsIn(const Entity& e, const Tables& t, int depth = 0);
// The entities an insert or dimension is drawn with, in place, properties resolved for ByBlock and layer 0.
std::vector<Entity> expand(const Entity& e, const Tables& t, int depth = 0);
// Only the parts of an insert or dimension that may lie in `area`, in place. Quick also for blocks with thousands of parts.
// Colours and layers are left as the block has them.
void partsIn(const Entity& e, const Tables& t, const Box2& area, const std::function<void(const Entity&)>& each, int depth = 0);
// The block open for editing as it is now, its parts back in the block's own coordinates. Nothing when none is open.
std::optional<BlockDef> openBlock(const Db& db);
double pickDistance(const Entity& e, const Tables& t, P2 p, double limit = 1e300);   // beyond `limit` any large number

// Takes out of `t` what nothing on the model or on any sheet uses, and gives it: {"layer", "Walls"}. `only`: one kind, or "" for all.
std::vector<std::pair<std::string, std::string>> dropUnused(Tables& t, const Db& db, const std::string& only = "");

// The drawing in memory. Each command is one undo step holding only what it touched.
class MemDb : public Db {
 public:
  const Entity* get(Id id) const override;
  Id add(Entity e) override;
  void set(Id id, Entity e) override;
  void erase(Id id) override;
  const std::vector<Id>& order() const override;        // of the current space
  void setOrder(std::vector<Id> ids) override;
  const Tables& tables() const override { return *tables_; }
  void setTables(Tables t) override;
  const Box2& box(Id id) const override;
  const std::vector<std::pair<Box2, Id>>* boxes() const override;
  bool lookUp(const Box2& b, std::vector<Id>& out) const override;
  void begin(const std::string& label) override;
  void commit() override;
  void rollback() override;
  bool undo() override;
  bool redo() override;
  void clearUndo() { undo_.clear(), redo_.clear(); }
  const std::string undoLabel() const { return undo_.empty() ? "" : undo_.back().label; }
  const std::string redoLabel() const { return redo_.empty() ? "" : redo_.back().label; }

  // "" is the model; otherwise a layout's name. New objects go to the current space.
  std::string space;
  std::string file;                                     // where the drawing is saved, or its name; for fields
  bool asGiven = false;                                 // what is added keeps its height and handle
  std::string notice;                                   // what the last commit has to say; empty for nothing
  bool updateFields(bool dates);                        // works out texts with fields again; true when one changed
  void setHandle(Id id, const std::string& h);          // no change to the drawing itself
  const std::vector<Id>& orderOf(const std::string& sp) const;
  std::uint64_t rev(Id id) const;                       // changes whenever the object does
  std::uint64_t change() const { return change_; }      // changes whenever anything does
  std::uint64_t tablesRev() const { return tablesRev_; }
  std::size_t size() const { return items_.size(); }

 private:
  using Ptr = std::shared_ptr<const Entity>;
  using Order = std::shared_ptr<std::vector<Id>>;
  static constexpr std::uint32_t kNew = ~0u;
  struct Item { Ptr e; std::uint64_t rev = 0; mutable std::optional<Box2> box; mutable std::uint32_t seat = kNew; };   // its place in the finder's list
  struct Step {
    std::string label;
    std::vector<std::pair<Id, std::pair<Ptr, Ptr>>> items;
    std::map<std::string, Order> o0, o1;
    std::shared_ptr<const Tables> t0, t1;
  };
  void put(Id id, Ptr e);
  void dropPictures(const Tables& was, const Tables& is);
  void followBoundaries();
  void followFields();
  bool followConstraints();                             // false: the change cannot keep them
  void note(Id id);
  std::vector<Id>& own(const std::string& sp);
  void compact() const;
  void apply(const Step& s, bool forward);
  std::unordered_map<Id, Item> items_;
  mutable std::vector<std::pair<Box2, Id>> boxes_;
  mutable std::uint64_t boxesAt_ = 0, boxesAsked_ = 0;                   // the change they were gathered at
  mutable std::string boxesIn_;                         // and the space
  // The tree is made when a large drawing has been looked through a few times, and stays while objects change:
  // those are kept apart and looked at one by one, until there are too many of them.
  struct Finder {
    bool made = false;
    unsigned asked = 0;
    std::string space;
    std::vector<Id> ids;
    BoxTree tree;
    std::unordered_set<Id> changed;
  };
  mutable Finder finder_;
  void forgetFinder() const { finder_ = {}; }
  mutable std::map<std::string, Order> orders_;
  mutable std::unordered_set<Id> gone_;                 // erased, still to be taken out of the orders
  std::shared_ptr<const Tables> tables_ = std::make_shared<const Tables>();
  std::vector<Step> undo_, redo_;
  bool recording_ = false;
  int nested_ = 0;                                      // commands started by a routine that is one step itself
  Step now_;
  std::unordered_map<Id, Ptr> before_;
  Id next_ = 1;
  std::uint64_t change_ = 1, tablesRev_ = 1;
};

}  // namespace ak::draft
