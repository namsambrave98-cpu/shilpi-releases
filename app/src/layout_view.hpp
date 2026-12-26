// Layouts on screen: the page tabs, the page with its details, working inside a detail,
// the Layouts panel, and the New layout, Layout properties and Print windows.
//
// The page and the active detail are two more view panels of the app, so drawing, snapping,
// picking, dragging and the gumball work there as they do in the model views. Which layout
// and detail are open is Document::view(), so typed commands and this screen agree.
#pragma once

#include "print_dest.hpp"

#include <akriti/layouts.hpp>
#include <akriti/render/detail.hpp>

#include <imgui.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ak::app {

class App;
struct ViewPanel;

class LayoutsUi {
 public:
  explicit LayoutsUi(App& app);
  ~LayoutsUi();

  // Draws the page when one is open. True when it took the place of the model views.
  bool area(const ImVec2& pos, const ImVec2& size);
  void tabs(const ImVec2& pos, const ImVec2& size);  // the strip of tabs under the views
  // Hooks of App::viewport for the page and the active detail.
  bool passive(int index) const;                    // the page while a detail is active: only looked at
  void fit(ViewPanel& v, double aspect);            // zoom extents: the page, or the model in the detail
  void prepare(ViewPanel& v, int index);            // display options
  void underlay(const ViewPanel& v, int index, ImDrawList* dl, ImVec2 p0, ImVec2 avail);   // paper and details
  std::string title(int index) const;
  void clickedTwice(int index, ImVec2 mouse);       // into the detail under the mouse, or out of it
  bool snapThrough(const ViewPanel& v, double px, double py, double w, double h, std::string& kind, Vec3& at);

  void windows();
  void detailProperties(ObjectId id);
  bool command(const std::string& line);
  bool inFront() const;                             // the Layouts panel was clicked last
  bool takesKeys() const;                           // and one of its own keys is pressed
  void menu();                                      // the Layout menu

 private:
  struct Shown {                                    // a detail's picture, redrawn when something changed
    std::unique_ptr<render::ViewportRenderer> vr;
    std::string key;
    ImVec2 a, b;                                    // the part on screen
  };
  void page(const ImVec2& pos, const ImVec2& size);
  ImVec2 toScreen(double x, double y) const;
  double pixelsPerMm() const;
  void drawDetail(ImDrawList* dl, const Object& o, ImVec2 p0, ImVec2 avail);
  void enter(ObjectId detail);
  void storeActive(bool now);
  void layoutMenu(LayoutId id);
  void dragPage(LayoutId id, bool several);
  void viewToDetail(int view);                      // into the selected details, or a new one
  void pageWords(LayoutId id);
  void panel();
  void startRename(LayoutId id);
  void newWindow();
  void propertiesWindow();
  void printWindow();
  void preview(const layouts::Page& p, ImVec2 at, float scale);
  bool sizeFields(double& w, double& h);
  void doPrint();
  void run(const std::function<void()>& f);
  // print_window.cpp
  void openPrint(LayoutId page = 0);                // on that page, the open one or the model view being worked in
  void modelOptions();
  void pickArea();
  layouts::ViewPrint viewToPrint() const;
  std::vector<LayoutId> pagesToPrint() const;
  layouts::PrintOptions printOptions() const;
  layouts::Page onOtherPaper(layouts::Page p) const;
  void printSetups();
  struct SheetList;                                 // every sheet of 2D, 3D and BIM
  void syncList();
  void listOptions();
  void sheetSets();
  void listPreview();
  void printList(const std::string& base);
  std::string draftColours() const;
  std::shared_ptr<SheetList> list_;

  App& a_;
  LayoutId last_ = 0;                               // the page shown last frame
  int modelView_ = 3;                               // the active model view to go back to
  std::map<ObjectId, Shown> shown_;
  // The camera of the active detail while it is being moved; kept in the document afterwards.
  ObjectId active_ = 0;
  std::string activeKey_;                           // the detail as it was when the camera was taken from it
  render::Camera stored_;
  double movedAt_ = -1;
  layouts::Rect activeFrame_;
  BBox modelBox_;
  std::uint64_t modelBoxAt_ = ~std::uint64_t(0);
  const BBox& modelBox();

  bool panelFront_ = false;
  int panelAt_ = -9;                                // the frame the panel was drawn in
  bool panel_ = false, new_ = false, props_ = false, print_ = false;
  bool inPanel_ = false;                            // the menu being drawn belongs to a row of the panel
  bool titleBlock_ = false;                         // of the next new layout
  bool front_ = false;                              // bring the window just opened to the front
  LayoutId menuFor_ = 0, renaming_ = 0, propsFor_ = 0;
  std::string renameText_, search_;
  bool renameFocus_ = false;
  std::set<LayoutId> sel_;
  LayoutId anchor_ = 0;
  layouts::NewLayout make_;
  int unit_ = 0;                                    // of the size fields: mm, cm, inch
  std::string importPath_;
  std::unique_ptr<Document> import_;
  std::set<LayoutId> importSel_;
  // Print window
  layouts::PrintOptions opt_;
  int which_ = 0;                                   // 0 the open page, 1 all, 2 chosen, 3 a model view
  layouts::ViewPrint sheet_;                        // for a model view: paper, margins, area, place
  int pane_ = 3, displayAs_ = 0;                    // which view; 0 = drawn as on screen, else kModes
  bool fit_ = true;
  SheetTemplateWindow templates_;
  double onPaper_ = 1, inModel_ = 10;               // the scale, in the units below
  int paperUnit_ = 0, modelUnit_ = 0;
  bool picking_ = false, pickDown_ = false;         // drawing the window to print in the view
  ImVec2 pickFrom_{0, 0};
  std::set<LayoutId> chosen_;
  int previewAt_ = 0;
  bool ownDefault_ = false;
  double defaultWidth_ = 0.25;
  std::string previewKey_;
  std::optional<layouts::Page> preview_;
  std::string printNote_;
  bool prefsRead_ = false;                          // the settings of the last print, kept between runs
  bool eachFile_ = false, openAfter_ = false;       // a file for every page; show the PDF afterwards
  std::string otherPaper_;                          // print on this size instead of the page's own; empty = its own
  std::string setupName_;
};

}  // namespace ak::app
