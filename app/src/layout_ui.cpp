// Layers, print display and layouts in the app: the commands that belong to the screen
// rather than to the document.
#include "app.hpp"
#include "layers_panel.hpp"
#include "layout_view.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace ak::app {

namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
}  // namespace

bool App::layoutCommand(const std::string& line) {
  if (layoutsUi_->command(line)) return true;
  std::stringstream ss(line);
  std::string cmd, arg, arg2;
  ss >> cmd >> arg >> arg2;
  const std::string c = lower(cmd), a = lower(arg);
  if (c == "layer" && arg.empty()) {
    layersUi_->openWindow();
    return true;
  }
  if (c == "layerstatemanager") {
    layersUi_->openStates();
    return true;
  }
  if (c == "printdisplay") {
    // PrintDisplay [On|Off|Toggle] [pixels for one mm], or PrintDisplay Color Print|Display
    if (a == "color" || a == "colour") {
      const std::string to = lower(arg2);
      printColors_ = to == "print" ? true : to == "display" ? false : !printColors_;
      print(printColors_ ? "Print display shows print colours" : "Print display shows display colours, with print widths");
      savePrefs();
      return true;
    }
    bool on = a == "on" ? true : a == "off" ? false : !printDisplay_;
    double t = std::atof((a == "on" || a == "off" || a == "toggle" ? arg2 : arg).c_str());
    if (t > 0) {
      printThickness_ = float(std::clamp(t, 1.0, 60.0));
      if (a != "off") on = true;
    }
    printDisplay_ = on;
    print(on ? "Print display on: views show print widths and " + std::string(printColors_ ? "print" : "display") + " colours. PrintDisplay Off turns it off." : "Print display off");
    savePrefs();
    return true;
  }
  if (c == "linetypedisplay") {
    linetypeDisplay_ = a == "on" ? true : a == "off" ? false : !linetypeDisplay_;
    print(linetypeDisplay_ ? "Linetypes are shown in the views" : "Every line is shown continuous in the views; linetypes still print");
    savePrefs();
    return true;
  }
  return false;
}

// What a model view draws beyond its own switches.
void App::applyPrintDisplay(render::DisplayOptions& o) const {
  o.printDisplay = printDisplay_;
  o.displayColors = !printColors_;
  o.pixelsPerMm = printThickness_ * std::max(1.f, ImGui::GetFontSize() / 15.f);
  o.linetypes = linetypeDisplay_;
  o.patternScale = doc_.state().linetypeScale;
  o.hatchScale = doc_.state().hatchScale;
}

}  // namespace ak::app
