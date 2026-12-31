#include <akriti/steel/keys.hpp>

namespace ak::steel {

const std::vector<Key>& keys() {
  // Every chord Tekla uses is taken on this screen, so none of them falls through to the
  // program's own meaning (Ctrl+Q would close it, Ctrl+P would print).
  static const std::vector<Key> k{
      {"Ctrl+Q", "SteelQuickLaunch", "", "Search commands, components and drawings"},
      {"Ctrl+C", "Copy", "", "Copy"},
      {"Ctrl+M", "Move", "", "Move"},
      {"Shift+C", "SteelCopyProperties", "", "Copy properties from the picked piece"},
      {"Shift+V", "SteelPasteProperties", "", "Paste them on the picked pieces"},
      {"Alt+Enter", "SteelPropertiesDialog", "", "Properties, or the joint's dialog"},
      {"D", "SteelDirect", "", "Direct modification on or off"},
      {"S", "SteelSmartSelect", "", "Smart select: drag a handle without picking first"},
      {"H", "SteelHighlight", "", "Highlight under the pointer on or off"},
      {"F2", "SteelSelect All", "", "All selection switches on"},
      {"F3", "SteelSelect Parts", "", "Select parts only"},
      {"Alt+P", "SelPrev", "", "Previous selection"},
      {"Ctrl+A", "SelAll", "", "Select all"},
      {"Shift+H", "Hide", "", "Hide the picked objects"},
      {"Ctrl+G", "", "Selection filters are the switches under the view; saved filters are not there yet.", "Selection filter"},
      {"F4", "SteelSnap Reference", "", "Snap to reference points"},
      {"F5", "SteelSnap Geometry", "", "Snap to geometry points"},
      {"F6", "SteelSnap Nearest", "", "Snap to the nearest point"},
      {"F7", "SteelSnap Free", "", "Any position"},
      {"O", "Ortho", "", "Ortho"},
      {"X", "SteelHold X", "", "Hold X at the last point's value"},
      {"Y", "SteelHold Y", "", "Hold Y at the last point's value"},
      {"Z", "SteelHold Z", "", "Hold Z at the last point's value"},
      {"R", "SteelTyped Relative", "", "Typed points are from the last point"},
      {"A", "SteelTyped Plane", "", "Typed points are on the work plane"},
      {"G", "SteelTyped Global", "", "Typed points are in the model"},
      {"Ctrl+1", "SetDisplayMode Wireframe", "", "Parts as wireframe"},
      {"Ctrl+2", "SetDisplayMode Shaded", "", "Parts shaded"},
      {"Ctrl+3", "SetDisplayMode Technical", "", "Hidden lines"},
      {"Ctrl+4", "SetDisplayMode Rendered", "", "Parts rendered"},
      {"Ctrl+5", "Isolate", "", "Show only the picked objects"},
      {"Shift+1", "", "Showing joints in their own style is not in this version yet.", "Joints as wireframe"},
      {"Shift+2", "", "Showing joints in their own style is not in this version yet.", "Joints shaded"},
      {"Shift+3", "", "Showing joints in their own style is not in this version yet.", "Joints with hidden lines"},
      {"Shift+4", "", "Showing joints in their own style is not in this version yet.", "Joints rendered"},
      {"Shift+5", "", "Showing joints in their own style is not in this version yet.", "Only picked joints"},
      {"Ctrl+I", "", "A list of saved views is not there yet; the tabs under the view switch views.", "List of views"},
      {"Ctrl+P", "SteelPlanView", "", "3D view or plan"},
      {"Ctrl+Tab", "NextViewport", "", "Next view"},
      {"Home", "Zoom All Extents", "", "Fit the model"},
      {"End", "UndoView", "", "Previous view"},
      {"PageUp", "SteelZoom In", "", "Zoom in"},
      {"PageDown", "SteelZoom Out", "", "Zoom out"},
      {"Shift+Space", "Zoom All Selected", "", "Zoom to the picked objects"},
      {"P", "Pan", "", "Pan with the mouse"},
      {"V", "SteelViewPoint", "", "Turn about the point under the pointer"},
      {"Shift+X", "ClippingPlane", "", "Clip plane"},
      {"F11", "Fullscreen", "", "Full screen"},
      {"Shift+I", "SteelInquire", "", "Inquire about the picked pieces"},
      {"F", "Distance", "", "Measure a distance"},
      {"Ctrl+B", "SteelReport", "", "Reports"},
      {"Ctrl+F", "SteelComponents", "", "Applications and components"},
      {"Ctrl+J", "SteelAutoConnect", "", "AutoConnection"},
      {"Ctrl+L", "SteelDrawings", "", "Drawing list"},
      {"Alt+Left", "SteelShift OnPlane -1", "", "On plane, one step"},
      {"Alt+Right", "SteelShift OnPlane 1", "", "On plane, one step"},
      {"Alt+Down", "SteelShift Depth -1", "", "At depth, one step"},
      {"Alt+Up", "SteelShift Depth 1", "", "At depth, one step"},
      {"Alt+Space", "SteelShift Rotation 1", "", "Turn the picked parts 90 degrees"},
      {"Shift+P", "SteelPrintDrawing", "", "Print the open drawing"},
      {"Ctrl+PageDown", "SteelNextDrawing 1", "", "Next drawing"},
      {"Ctrl+PageUp", "SteelNextDrawing -1", "", "Previous drawing"},
      {"B", "", "Drawing colour mode is not in this version yet.", "Drawing colours"},
      {"Ctrl+E", "Options", "", "Advanced options"},
      {"Ctrl+H", "", "Phases are not in this version yet.", "Phases"},
      {"Ctrl+U", "", "Views are always up to date here.", "Update the view"},
      {"Ctrl+K", "", "The contextual toolbar is not in this version yet.", "Contextual toolbar"},
      {"Ctrl+T", "", "There is nothing to turn here yet.", "Turn (drawings)"},
      {"Ctrl+R", "", "Turn the view with a right-button drag, or Ctrl and the middle button.", "Rotate with the mouse"},
      {"F8", "", "Views turn freely here.", "No rotation"},
      {"Shift+F", "", "Fly is not in this version yet.", "Fly"},
      {"F9", "", "Grid snap is in the snap row under the view.", "Grid snap"},
      {"F12", "", "Nothing is on F12 here.", "F12"},
      {"Left", "SteelPan 1 0", "", "Move the view"},
      {"Right", "SteelPan -1 0", "", "Move the view"},
      {"Up", "SteelPan 0 1", "", "Move the view"},
      {"Down", "SteelPan 0 -1", "", "Move the view"},
      {"Ctrl+Left", "SteelTurn -15 0", "", "Turn 15 degrees"},
      {"Ctrl+Right", "SteelTurn 15 0", "", "Turn 15 degrees"},
      {"Ctrl+Up", "SteelTurn 0 15", "", "Turn 15 degrees"},
      {"Ctrl+Down", "SteelTurn 0 -15", "", "Turn 15 degrees"},
      {"Shift+Left", "SteelTurn -5 0", "", "Turn 5 degrees"},
      {"Shift+Right", "SteelTurn 5 0", "", "Turn 5 degrees"},
      {"Shift+Up", "SteelTurn 0 5", "", "Turn 5 degrees"},
      {"Shift+Down", "SteelTurn 0 -5", "", "Turn 5 degrees"},
      {"Insert", "SteelCentre", "", "Centre the view on the pointer"},
      {"Tab", "", "There is one snap point here: move the pointer to pick another.", "Next snap point"},
      {"Shift+Tab", "", "There is one snap point here: move the pointer to pick another.", "Previous snap point"},
  };
  return k;
}

const Key* keyFor(const std::string& chord) {
  for (const Key& k : keys())
    if (chord == k.chord) return &k;
  return nullptr;
}

std::string typedPoint(const std::string& text) {
  if (text.size() < 2) return text;
  const std::string rest = text.substr(1);
  if (rest.find_first_not_of("0123456789.,-+*' \"<") != std::string::npos) return text;
  if (text[0] == '@') return "r" + rest;
  if (text[0] == '$') return rest;
  if (text[0] == '!') return "w" + rest;
  return text;
}

}  // namespace ak::steel
