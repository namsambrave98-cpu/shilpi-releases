// What the Structural screen keeps while it is up.
#pragma once

#include "../app.hpp"

#include <akriti/steel/drawing.hpp>
#include <akriti/steel/handles.hpp>
#include <akriti/steel/joint_settings.hpp>
#include <akriti/steel/model.hpp>
#include <akriti/steel/picture.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/report.hpp>
#include <akriti/steel/select.hpp>

#include <imgui.h>

#include <map>
#include <optional>
#include <set>

namespace ak::app {

struct App::SteelUi {
  std::string profileFilter, componentFilter;
  int drawingType = 0;                 // 0 all, then W A J G
  std::set<int> chosen;
  int open = -1;                       // the drawing shown in place of the views
  int openWas = -1;                    // the same a frame ago
  std::string outputFolder;            // where files named without a folder go (told to steel::setOutputFolder)
  std::string connectLine;             // "SteelConnect 146": the component being placed, or placed last
  std::uint64_t made = 0;              // the document's change count the sheet was made at
  int madeFor = -1;
  steel::Sheet sheet;
  std::string problem;
  float zoom = 1;
  ImVec2 pan{0, 0};
  // marks are worked out once for each change of the document
  std::uint64_t marksAt = 0;
  std::map<ObjectId, steel::Marks> marks;
  std::uint64_t listAt = 0;
  std::vector<std::string> states;
  // the command that stays on, and how many objects there were when it began
  std::string stayName;
  std::size_t stayMark = 0;
  bool gridAsked = false;

  // ---- keys and screen habits (steel/keys.cpp)
  bool direct = true, smart = false, highlight = true;
  bool toolbar = true, barHidden = false;   // the small toolbar beside a pick
  std::vector<ObjectId> barFor;
  ImVec2 barAt{0, 0}, barSize{0, 0};
  steel::Switches pick;                  // what a click takes
  steel::SelectIndex index;
  ImVec2 hoverMouse{-1, -1};             // where the pointer was when hoverIds were found
  std::uint64_t hoverChange = 0;
  std::vector<ObjectId> hoverIds;        // what a click there would take
  // direct modification (steel/handles.cpp)
  struct Shown {
    ObjectId id;
    steel::Grip grip;
    ImVec2 screen;
  };
  std::map<int, std::vector<Shown>> shown;   // by view
  std::pair<ObjectId, std::string> hot{kNoObject, ""};
  std::set<std::pair<ObjectId, std::string>> grips;   // picked handles
  struct Drag {
    bool on = false, moved = false, snapOff = false, osnap = true;
    int view = 0;
    ObjectId id = kNoObject;
    std::string name;
    Vec3 from;
    ImVec2 press{0, 0};
    std::optional<Plane> plane;              // the view's own, to be put back
  } drag;
  struct Dimension {
    bool on = false, hot = false;
    ImVec2 a, b, c, d, at;
    std::string text;
  };
  std::map<int, Dimension> dims;
  ObjectId lengthOf = kNoObject;             // the member whose length is being typed
  std::string lengthText;
  bool lengthFresh = false, startLeft = true;
  int lengthEnd = 1;                         // 0 the start moves, 1 the end, 2 both
  ImVec2 lengthAt{0, 0};
  // a component's dialog (steel/dialog.cpp)
  struct Dialog {
    bool open = false, focus = false;
    int number = 0;
    steel::JointValues values;
    std::set<std::string> ticked, varies, edited;
    std::map<std::string, std::string> used;
    std::uint64_t usedAt = 0;
    std::vector<ObjectId> got;
    std::vector<steel::Picture> pictures;
    std::string setting = "standard", saveAs, wantTab;
  } dialog;
  std::map<int, steel::JointValues> nextValues;   // set with nothing picked: for the next made
  // typed in the property pane and not yet put on the pieces: Modify does that
  std::map<std::string, std::string> pending;
  std::vector<ObjectId> pendingFor;
  std::string creating;                  // the creation command the pane last turned to
  int lineAxis = -1, lineIndex = 0;      // the grid line the view was last turned to
  int lineView = 0;                      // that view, how it looks and the plane it was given: turned away, it gives the plane back
  render::ViewKind lineKind = render::ViewKind::Perspective;
  std::optional<Plane> linePlane;
  bool numberingOpen = false;            // the numbering setup window
  steel::NumberingSettings numbering;
  // the report window: which list, and the list as it was at that change of the model
  std::string reportKind;                // empty: shut. "preview" is what numbering would change
  steel::Table report;
  std::string reportNote;
  bool reportFocus = false;
  std::uint64_t reportAt = 0;
  bool typing = false;                   // the command line was clicked: letters are text there
  bool hold[3] = {false, false, false};  // X, Y, Z held at the last point's value
  char typedMode = 0;                    // 'r' from the last point, 'w' in the model, 0 the work plane
  std::optional<Vec3> pivot;             // V: the view turns about this
  std::vector<std::pair<std::string, std::string>> copied;   // Shift+C
  std::string copiedKind;
  bool quickOpen = false, quickFocus = false;
  std::string quick;
  bool numberOpen = false, numberFocus = false, numberActive = false;   // active: the box itself reads the keys
  int numberLeft = -9;                   // the frame it was answered in
  std::string number;
  ImVec2 numberAt{0, 0};
};

}  // namespace ak::app
