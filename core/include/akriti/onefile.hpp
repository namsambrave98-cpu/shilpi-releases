// Akriti: the drafting screen and the model are one drawing.
//
// Lines, arcs, circles, ellipses, polylines, splines and points of the drawing's
// model space are the flat curves of the model, at the height the drawing keeps
// for them. Dimensions and leaders are dimensions and leaders on both sides, with one
// list of styles. Text, hatches and block inserts are shown in the model as they look
// in the drawing and are changed there. Whatever a
// drawing cannot hold (solids, surfaces, meshes, tilted curves) stays in the
// model; the drafting screen shows it from above.
//
// `sync` carries over what changed on either side since the last time, so the
// side that was not touched keeps everything it knows that the other cannot.
#pragma once

#include <akriti/document.hpp>
#include <akriti/draft/db.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ak::onefile {

struct Links {
  struct Item {
    ObjectId obj = kNoObject;
    draft::Id ent = 0;
    std::uint64_t objRev = 0, entRev = 0;
    TopoDS_Shape shape;       // the shape as last seen, to tell a moved curve from a renamed one
    bool owned = false;       // shown in the model, made and changed by the drawing
  };
  struct LayerPair {
    LayerId model = 0;
    std::string drawing;
    Color color{};
    bool visible = true, locked = false;
  };
  // Dimension styles are the annotation styles of the model, by name.
  struct StylePair {
    std::string name;
    std::map<std::string, std::string> set;   // as both sides had it last
  };
  std::vector<StylePair> styles;
  std::string style;          // the current one, as last seen
  std::vector<Item> items;
  std::vector<LayerPair> layers;
};

enum class Side { Drawing, Model };

struct Report {
  int madeInModel = 0, changedInModel = 0, removedInModel = 0;
  int madeInDrawing = 0, changedInDrawing = 0, removedInDrawing = 0;
  std::vector<std::string> notes;
  bool model() const { return madeInModel || changedInModel || removedInModel; }
  bool drawing() const { return madeInDrawing || changedInDrawing || removedInDrawing; }
};

// Millimetres in one unit of the drawing.
double mmPerUnit(const draft::MemDb& db);
// Model units in one unit of the drawing.
double modelPerUnit(const draft::MemDb& db, const Document& doc);

// Carries changes both ways; where both sides changed the same thing, `from` wins.
// Each side gets at most one undo step.
Report sync(draft::MemDb& db, Document& doc, Links& links, Side from);

// The shape in the model of an entity (null: not shown there), and whether the drawing owns it.
TopoDS_Shape shapeOf(const draft::Entity& e, const draft::Tables& t, double mm, bool* owned = nullptr);
// The entity a model object is in the drawing: nothing for what a drawing cannot hold.
std::optional<draft::Entity> entityOf(const Object& o, double mm);

// Model objects the drawing does not hold: the drafting screen shows these from above,
// and a DWG or DXF cannot keep them.
std::vector<ObjectId> modelOnly(const Document& doc, const Links& links);

// The links as text to keep in the file, by the place of each entity in the drawing.
std::string writeLinks(const Links& links, const draft::MemDb& db);
// Call with the drawing and model just read from the same file, before anything is undone to: the
// model's text gets back the letters it shares with the drawing's, and the undo list is emptied.
void readLinks(Links& links, const std::string& text, const draft::MemDb& db, Document& doc);

}  // namespace ak::onefile
