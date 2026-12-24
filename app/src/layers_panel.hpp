// The Layers panel: the layer tree with every column, its toolbar, menus and keys, the
// Layer State Manager, the layer list in the status bar, and the print settings of the
// selected objects. All changes go through ak::layers, so each is one undo step.
#pragma once

#include <akriti/document.hpp>

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace ak::app {

class LayersPanel {
 public:
  LayersPanel(Document& doc, std::function<void(const std::string&)> print) : doc_(doc), print_(std::move(print)) {}

  void draw();              // inside the side panel, or in its own window
  void windows();           // the floating Layers window and the Layer State Manager, when open
  void statusPane();        // the current layer in the status bar, with a list to pick from
  // Rows of a table of the Properties panel, for the selection.
  void objectProperties();   // linetype, print colour and width
  void sectionProperties();  // section style
  void openStates() { statesOpen_ = statesFront_ = true; }
  void openWindow() { floating_ = windowFront_ = true; }
  bool floating() const { return floating_; }
  // Clicked last, and nothing has been typed for the command line since.
  bool inFront() const;
  bool takesKeys() const;   // in front, and one of its own keys is pressed

 private:
  enum Column { cName, cCurrent, cOn, cLock, cColor, cMaterial, cLinetype, cPrintColor, cPrintWidth, cSection, cModelOn,
                cNewDetailOn, cViewOn, cViewColor, cViewPrintColor, cViewPrintWidth, cCount };
  struct Shown {
    LayerId id;
    int depth;
    bool hasChildren;
  };
  std::vector<Shown> rows() const;
  // The layers a click on `id` acts on: every selected one when it is among them.
  std::vector<LayerId> targets(LayerId id) const;
  std::vector<LayerId> selected() const;
  void toolbar();
  void table(const std::vector<Shown>& rows);
  void nameCell(const Shown& r, const Layer& l, const std::vector<Shown>& rows);
  void contextMenu(LayerId id, int column);
  void keys(const std::vector<Shown>& rows);
  void toolsMenu();
  void filterMenu();
  void stateManager();
  bool sectionEditor(SectionStyle& s);
  void run(const std::function<void()>& f);   // prints what went wrong instead of throwing
  void newLayer(bool sub, bool random);
 public:
  Color newLayerColor{0, 0, 0};   // Options > Appearance
 private:
  void startRename(LayerId id);

  Document& doc_;
  std::function<void(const std::string&)> print_;
  std::set<LayerId> sel_;
  LayerId anchor_ = kNoLayer;     // where a Shift range starts
  LayerId cursor_ = kNoLayer;     // moved by the arrow keys
  LayerId renaming_ = kNoLayer;
  std::string renameText_;
  bool renameFocus_ = false;
  bool renameNew_ = false;        // just made: Tab makes the next one
  std::string search_;
  bool sorting_ = false;
  int sortColumn_ = 0;
  bool sortDown_ = false;
  bool floating_ = false, statesOpen_ = false;
  bool windowFront_ = false, statesFront_ = false;   // bring it before the other windows once
  // Filters: a layer shows when it passes every one that is on.
  bool fOn_ = false, fOff_ = false, fLocked_ = false, fUnlocked_ = false, fObjects_ = false, fEmpty_ = false, fSelected_ = false;
  std::set<LayerId> filterSel_;
  std::string stateSel_, stateName_;
  bool matching_ = false;         // Match properties: the next click names the source
  std::vector<LayerId> matchTo_;
  LayerId editing_ = kNoLayer;    // whose colour or section popup is open
  unsigned colourSeed_ = 1;
  bool confirmDelete_ = false;
  bool front_ = false;            // clicked last: the arrows, F2, Delete ... are the panel's
  int drawnAt_ = -10;
  std::vector<LayerId> toDelete_;
};

// "Default", "Hairline" ... as a list to pick from; true when one was picked.
bool printWidthList(double current, double& picked);
bool linetypeList(const Document& doc, const std::string& current, std::string& picked);

}  // namespace ak::app
