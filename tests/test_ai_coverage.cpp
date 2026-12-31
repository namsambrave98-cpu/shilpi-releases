// Every tool on the toolbars of the 3D, BIM and Structural screens, and every command, can be used by the AI
// from a script, or stands in the list below with the reason. When this fails after a tool was added: make it
// reachable, or say here why it is the person's.
#include "../ai/src/toolbox_impl.hpp"
#include "../app/src/ribbon.hpp"

#include <doctest.h>

#include <map>
#include <set>
#include <string>

using namespace ak;
using namespace ak::app;

namespace {

// Buttons that are not commands a script runs, and what a script does instead.
const std::map<std::string, const char*>& inTheWindow() {
  static const std::map<std::string, const char*> m = {
      // files: scripts have their own calls, which ask the person
      {"Open", "open(path)"}, {"Save", "save(path)"}, {"SaveAs", "save(path)"}, {"Import", "open(path, {import: true})"},
      {"Export", "exportTo(path)"}, {"New", "the person starts a new file; an AI app opens a slot"},
      // history and the clipboard
      {"Cancel", "there is no command half way in a script"}, {"Paste", "the clipboard is the person's"},
      {"Cut", "the clipboard is the person's"}, {"CopyToClipboard", "the clipboard is the person's"},
      // picking with the mouse: a script names what it means with select()
      {"Lasso", "select(list)"}, {"SelBrush", "select(list)"}, {"SelBrushPoints", "select(list)"}, {"SelCircular", "select(list)"},
      {"SelFence", "select(list)"}, {"SubDFaceEdgeVertexToggle", "what a click takes; scripts name faces and edges"},
      // how the person's window is laid out
      {"3View", "window layout"}, {"NewViewport", "window layout"}, {"CloseViewport", "window layout"},
      {"NewFloatingViewport", "window layout"}, {"SplitViewportHorizontal", "window layout"}, {"SplitViewportVertical", "window layout"},
      {"Crosshair", "window setting"}, {"Camera", "see_view takes its own picture"}, {"NextPage", "cad.Layout and the page commands"},
      {"PreviousPage", "cad.Layout and the page commands"}, {"Sketch", "screen('sketch')"}, {"AiAssistant", "this assistant"},
      // panels, whose work has commands of its own
      {"Properties", "o.name, o.layer, o.color and steel.set"}, {"AnnotationStyles", "cad.SaveAnnotationStyle and the other style commands"},
      {"BlockManager", "cad.Block, cad.Insert and the other block commands"}, {"LayerStateManager", "cad.LayerState"},
      {"Layouts", "cad.Layout"}, {"Libraries", "a panel to browse; bim.* places library things"}, {"Lights", "the light commands"},
      {"NamedSelections", "select(list)"}, {"Grasshopper", "nodes(), graph() and graph.edit()"}, {"EditLightByLooking", "cad.EditLightByHighlight"},
      // needs the window: the renderer, animation, sculpting brushes, handles
      {"Render", "see_view with style 'rendered'"}, {"RenderArctic", "see_view with style 'rendered'"},
      {"RenderInWindow", "see_view with style 'rendered'"}, {"RenderPreview", "see_view with style 'rendered'"},
      {"RenderWindow", "see_view with style 'rendered'"}, {"RecordAnimation", "a film made in the window"},
      {"PlayAnimation", "plays in the window"}, {"Sculpt", "brushes are the person's"}, {"SculptBrush", "brushes are the person's"},
      {"SculptCancel", "brushes are the person's"}, {"Sculptris", "brushes are the person's"}, {"ReverseEngineer", "a panel; the fitting commands run from scripts"},
      {"EditPtOn", "handles to drag; cad.MoveUVN and points() edit them"},
      // the BIM screen's own buttons
      {"BimBackground", "a setting of the BIM screen"}, {"BimUpdate", "the BIM screen reloads by itself"}, {"SendToLapin", "bim.* works on the BIM model"},
      {"MakeBimElement", "bim.* makes elements"}, {"MakeFamily", "added by the BIM side of the program; cad.MakeFamily there"}, {"EditFamily", "added by the BIM side; cad.EditFamily there"},
      {"PlaceFamily", "added by the BIM side; cad.PlaceFamily there, or bim.*"},
  };
  return m;
}

void collect(const Tool& t, std::set<std::string>& out) {
  if (t.gap()) return;
  for (const std::string& line : {t.left, t.right})
    if (!line.empty()) out.insert(line.substr(0, line.find(' ')));
  for (auto& m : t.more) collect(m, out);
}

}  // namespace

TEST_CASE("AI coverage: every toolbar tool is reachable from a script, or listed with the reason") {
  const char* const screens[] = {"Model 3D", "BIM", "Structural"};
  std::set<std::string> used;
  for (int screen = 0; screen < 3; ++screen) {
    const BarLayout l = screen == 2 ? structuralBars(true) : standardBars(screen == 1, true);
    std::set<std::string> names;
    for (auto& b : l.bars)
      for (auto& t : b.tools) collect(t, names);
    int reached = 0;
    for (const std::string& n : names) {
      const CommandDef* d = ai::detail::findCommand(n);
      std::string why;
      if (d && ai::detail::kindOf(*d, why) != ai::detail::Kind::Refused) {
        ++reached;
        continue;
      }
      CAPTURE(screens[screen]);
      CAPTURE(n);
      CHECK((inTheWindow().count(n) || !why.empty()));
      used.insert(n);
    }
    MESSAGE(std::string(screens[screen]) << ": " << reached << " of " << names.size() << " tools run from a script");
    CHECK(reached * 10 >= int(names.size()) * 8);   // and most of them for real
  }
  // Nothing stays in the list that is not needed there.
  // (Some are commands of parts of the program that other tests bring in; those do no harm in the list.)
  for (const auto& [name, why] : inTheWindow()) {
    CAPTURE(name);
    CHECK((used.count(name) || ai::detail::findCommand(name)));
  }
}
