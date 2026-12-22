// Akriti core: work on the layer table (the Layers panel and the layer commands).
//
// Each function is one undo step. Functions that change the way layers look take a
// ViewContext: the model, a layout's page or a detail, so the panel's Layout and Detail
// columns and the plain ones go through the same code.
#pragma once

#include <akriti/document.hpp>

#include <string>
#include <vector>

namespace ak::layers {

// Layers top to bottom as a tree shows them, with their depth. Closed parents hide
// what is below them unless `all` is set.
struct Row {
  LayerId id;
  int depth;
  bool hasChildren;
};
std::vector<Row> tree(const Document& doc, bool all = false);

// A name nobody beside `parent`'s other sublayers has: "Layer 01", "Layer 02" ...
std::string freeName(const Document& doc, LayerId parent, const std::string& base = "");
Color randomColor(unsigned seed);

LayerId create(Document& doc, LayerId parent, const std::string& name = "", std::optional<Color> color = {},
               std::optional<LayerId> after = {});
// Throws std::runtime_error when a layer beside it has the name, or the name is empty.
void rename(Document& doc, LayerId id, const std::string& name);
// Change the given layers with `f`.
void edit(Document& doc, const std::string& label, const std::vector<LayerId>& ids, const std::function<void(Layer&)>& f);
// Put layers under `parent` (kNoLayer = the top level), before `before` or at the end.
// Layers can't go under themselves. Names already taken there throw.
void move(Document& doc, const std::vector<LayerId>& ids, LayerId parent, std::optional<LayerId> before = {});
void moveUp(Document& doc, const std::vector<LayerId>& ids);
void moveDown(Document& doc, const std::vector<LayerId>& ids);
void moveUpOneParent(Document& doc, const std::vector<LayerId>& ids);

// Objects on the layers (and on their sublayers), in every space.
std::vector<ObjectId> objectsOn(const Document& doc, const std::vector<LayerId>& ids, bool sublayers);
// Delete layers with their sublayers and the objects on them. The current layer, or a
// parent of it, can't be deleted (std::runtime_error).
void remove(Document& doc, const std::vector<LayerId>& ids);
std::vector<LayerId> duplicate(Document& doc, const std::vector<LayerId>& ids, bool withObjects);
int purgeEmpty(Document& doc);

// On, off and lock. Turning the current layer off is refused, as in Rhino.
void setVisible(Document& doc, const std::vector<LayerId>& ids, bool on);
void setLocked(Document& doc, const std::vector<LayerId>& ids, bool locked);
void oneLayerOn(Document& doc, LayerId id);
void allOn(Document& doc);

void changeObjectLayer(Document& doc, const std::vector<ObjectId>& objects, LayerId layer);
std::vector<ObjectId> copyObjectsToLayer(Document& doc, const std::vector<ObjectId>& objects, LayerId layer);

// Settings of a layout or a detail. An override that says the same as the layer is dropped.
const LayerOverride* overrideOf(const Document& doc, const ViewContext& view, LayerId id);
void editOverride(Document& doc, const ViewContext& view, const std::vector<LayerId>& ids,
                  const std::function<void(LayerOverride&)>& f);

// Copy everything but the name and place from one layer.
void matchProperties(Document& doc, const std::vector<LayerId>& ids, LayerId from);

// ---- layer states
void saveState(Document& doc, const std::string& name, const ViewContext& view = {});  // replaces one with the name
struct Restore {
  bool current = true, visible = true, locked = true, color = true, material = true, expanded = true, linetype = true,
       printColor = true, printWidth = true, section = true, newDetailOn = true;
};
// Layers are found by their path; layers that are gone are skipped, new ones left alone.
// Restored into a layout or detail, the state sets that view's own settings only.
int restoreState(Document& doc, const std::string& name, const Restore& what = {}, const ViewContext& view = {});
void renameState(Document& doc, const std::string& from, const std::string& to);
void deleteState(Document& doc, const std::string& name);

// "*" any text, "?" one character; without either, any part of the name. Case is ignored.
bool matches(const std::string& name, const std::string& pattern);
// Names sorted as people read them: 1, 2, 10.
bool naturalLess(const std::string& a, const std::string& b);

}  // namespace ak::layers
