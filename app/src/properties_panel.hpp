// The Properties panel. As in Rhino it is a row of pages that follow what is picked: the
// object's own page, its material, its texture mapping and a page for what kind of thing it
// is. With nothing picked it shows the active view, the open layout and the file.
// A change made with several objects picked goes to all of them; where they differ it says so.
#pragma once

#include <akriti/document.hpp>

#include <imgui.h>

#include <functional>
#include <string>
#include <vector>

namespace ak::app {

class App;
struct ViewPanel;

class PropertiesUi {
 public:
  explicit PropertiesUi(App& app) : a_(app) {}
  void draw();                  // the panel
  void windows();               // the details window
  void viewRows(ViewPanel& v);  // the View page, also in the Viewport properties window

 private:
  using Ids = std::vector<ObjectId>;
  struct Picked {
    Ids ids;
    std::vector<ObjectPtr> objs;
  };
  struct Page {
    const char* name;
    const char* icon;
  };
  // A box to type in. What is typed goes to the objects that were picked when typing began.
  void text(const char* id, const std::string& shown, const char* hint, const Ids& ids,
            std::function<void(const std::string&, const Ids&)> commit);
  void number(const char* id, double shown, bool same, const Ids& ids, std::function<void(double, const Ids&)> commit);
  void finishTyping();          // a box that went away before it was left
  void change(const Ids& ids, const char* label, const std::function<void(Object&)>& f);
  void attempt(const std::function<void()>& f);

  std::vector<Page> pages(const Picked& p) const;
  void tabs(const std::vector<Page>& list);
  void header(const Picked& p);
  void objectPage(const Picked& p);
  void attributes(const Picked& p);
  void geometry(const Object& o);
  void rendering(const Picked& p);
  void arrows(const Picked& p);
  Ids faceRefs() const;
  void partsPage();             // faces and edges picked with Ctrl+Shift+click
  void hatchPage(const Picked& p);
  void blockPage(const Picked& p);
  void userTextPage(const Picked& p);
  void bimPage(const Picked& p);
  void steelPage(const Picked& p);   // steel_ui.cpp
  bool modifyBar(bool waiting);      // Modify and Reset; true when Modify is to be done
  bool bimElement(const Picked& p);  // what a picked solid of the BIM model is; true when one is
  void layoutPage();
  void filePage();
  void detailsWindow();

  App& a_;
  std::string page_ = "Object";
  Ids lastPicked_;
  struct Typing {
    ImGuiID id = 0;
    std::string now, was;
    Ids ids;
    std::function<void(const std::string&, const Ids&)> commit;
    int frame = 0;
  } typing_;
  ObjectId detailsOf_ = kNoObject;
  bool detailsOpen_ = false;
};

}  // namespace ak::app
