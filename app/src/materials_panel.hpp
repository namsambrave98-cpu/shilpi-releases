// The Materials panel: the document's materials with their pictures, the material and
// texture editor, the built-in library, and the material and texture mapping of the
// selected objects (in Properties). Dragging a material onto a part gives it to the part.
#pragma once

#include "mapping_tools.hpp"

#include <akriti/document.hpp>
#include <akriti/materials.hpp>
#include <akriti/render/material_preview.hpp>

#include <imgui.h>

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace ak::app {

// A drop-down of materials with pictures: the document's own, then the library (picking one
// of those copies it into the document). `id` is a material id, "" for none.
bool materialCombo(const char* label, Document& doc, std::string& id, const char* none = "(display colour)");
// The same list without the drop-down, for a popup. True when something was picked.
bool materialList(Document& doc, std::string& id, const char* none);

class MaterialsPanel {
 public:
  struct Host {
    std::function<void(const std::string&)> print;
    std::function<void(const std::string&)> run;       // a command line
    std::function<void()> showRendered;                // turn Rendered on in the active view
    std::function<void()> openPanel;                   // bring the Materials tab to the front
  };
  MaterialsPanel(Document& doc, render::Gpu& gpu, const render::SceneCache& cache, Host host);
  ~MaterialsPanel();

  void newFrame();
  void draw();              // the tab
  void windows();           // the library, when open
  // The two pages of Properties. `faces` are single faces picked with Ctrl+Shift+click.
  void materialPage(const std::vector<ObjectId>& ids, const std::vector<ObjectId>& faces);
  void mappingPage(const std::vector<ObjectId>& ids);
  // In a view, right after its canvas item: takes a dropped material. `pick` says what is under the mouse.
  void dropOnView(const std::function<render::PickHit()>& pick);
  // A picture file dropped on the window: goes on the object under the mouse. False if it is no picture.
  bool dropPicture(const std::string& path);
  bool command(const std::string& line);
  void edit(const std::string& id) { current_ = id; }
  void showLibrary(const std::string& find) { libraryOpen_ = libraryFront_ = true, libraryFind_ = find; }
  MappingHandles& handles() { return handles_; }

 private:
  void grid();
  void toolbar();
  void editor();
  bool textureEditor(RenderMaterial& m, TexSlot slot);
  void decals(const std::vector<ObjectId>& ids);
  void preview(const RenderMaterial& m);
  void library();
  void assign(const std::string& id);
  void change(const char* what, const std::function<void()>& f);
  bool picture(const std::string& text);
  void pickPicture(RenderMaterial& m, TexSlot slot);
  void guard(const std::function<void()>& f);

  Document& doc_;
  Host host_;
  MappingHandles handles_;
  UvEditor uv_;
  std::function<void()> refresh_;
  std::unique_ptr<render::MaterialPreviews> previews_;
  std::unique_ptr<render::SceneCache> bigCache_;
  std::unique_ptr<render::ViewportRenderer> big_;
  Document bigScene_;
  MaterialPtr bigShown_;
  std::vector<MaterialPtr> bigParts_;
  int bigShape_ = 0;
  std::string current_;
  std::string find_, renaming_, renameText_;
  bool renameFocus_ = false;
  std::string libraryFind_, libraryGroup_ = "Wood";
  bool libraryOpen_ = false, libraryFront_ = false;
  bool editing_ = false;     // a slider is being dragged: one undo step for the whole drag
  float cell_ = 72;
  std::string dropped_;                    // a picture waiting to know what it was dropped on
  int droppedFor_ = 0;                     // frames it has waited
  Document mine_;                          // the materials in the person's own library folder
  std::vector<std::pair<std::string, std::string>> mineFiles_;   // id in mine_, file
  bool mineRead_ = false;
  void readMine();
  bool onlyUsed_ = false, onlyPicked_ = false;
  std::uint64_t usedAt_ = 0;               // the document change these were looked up for
  std::set<std::string> used_, lost_;      // materials in use; with a picture that is missing
  int channel_ = 1;
};

}  // namespace ak::app
