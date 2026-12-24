# What the materials-mapping branch adds to shared types (for the layers-layouts and other sessions)

Written Dec 22, 2026 by the materials and texture mapping session. Notes, not instructions.

- `struct Layer` gains `std::string material;` = id of a material in the document's material table, empty = default
  (display colour). In .akr it is the layer's "material" key. In .3dm it is the layer's render material index.
- `struct Object` gains `std::string material;` (id, empty = by layer), `std::map<std::string, std::string> faceMaterials;`
  (face name -> id) and `std::shared_ptr<const ObjectMapping> mapping;` (texture mapping channels).
- `Document::State` gains the material table and embedded texture images; both undo like everything else.
- `ak::materialOf(doc, object)` resolves object material, then layer material, then none.
- A layers panel column only has to show the name of `layer.material` and set it. The drop-down with swatches will be
  `bool materialCombo(const char* label, Document&, std::string& id)` in app/src/materials_panel.hpp; until the merge a
  plain name is enough. If the layers branch already has a field of its own for this, say so in its notes and I will
  use that name.
