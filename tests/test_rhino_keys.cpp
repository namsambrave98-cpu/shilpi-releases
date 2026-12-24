#include "../app/src/rhino_keys.hpp"

#include <doctest.h>

#include <map>

using namespace ak::app;

namespace {
int known(const std::string& name) {
  static const std::map<std::string, int> m = {{"SelNone", 2}, {"SelLast", 2}, {"SelCrv", 2}, {"Move", 1}, {"Line", 1}, {"Zoom", 1}, {"SetDisplayMode", 1}, {"Osnap", 1}, {"Point", 1}, {"Delete", 1}, {"Loft", 1}, {"Rotate", 1}, {"Polyline", 1}, {"PointsOff", 2}, {"SetView", 1}, {"CPlane", 1}, {"World", 1}, {"Perspective", 2}, {"Object", 1}, {"AutoAlignCPlane", 2}, {"C", 3}, {"L", 3}, {"PrintDisplay", 1}, {"Select", 1}, {"ViewportProperties", 2}, {"Parallel", 2}, {"Make2D", 1}, {"Rectangle", 1}, {"DocumentPropertiesPage", 2}, {"AnnotationStyles", 2}};
  const auto i = m.find(name);
  return i == m.end() ? 0 : i->second;
}
std::string line(const std::string& macro) { return fromRhinoMacro(macro, known).line; }
}  // namespace

TEST_CASE("Rhino's names for keys") {
  CHECK(keysFromRhino("F1") == "F1");
  CHECK(keysFromRhino("CtrlShiftF12") == "Ctrl+Shift+F12");
  CHECK(keysFromRhino("AltF") == "Alt+F");
  CHECK(keysFromRhino("CtrlAltD3") == "Ctrl+Alt+3");
  CHECK(keysFromRhino("Control + Shift + e") == "Ctrl+Shift+E");
  CHECK(keysFromRhino("MacCommand+Alt+.") == "Ctrl+Alt+Period");
  CHECK(keysFromRhino("Shift+Ctrl+PageUp") == "Ctrl+Shift+PageUp");
  CHECK(keysFromRhino("Ctrl") == "");
  CHECK(keysFromRhino("ShiftNudgeKeyStep") == "");
  CHECK(keysFromRhino("F13") == "");
}

TEST_CASE("Rhino's settings file") {
  const std::string xml = R"(<?xml version="1.0" encoding="utf-8"?>
<settings id="2.0">
  <settings>
    <child key="Options">
      <child key="General"><entry key="F9">not a key</entry></child>
      <!-- <child key="ShortcutKeys"><entry key="F8">no</entry></child> -->
      <child key="ShortcutKeys">
        <entry key="F1">'_SetDisplayMode _Viewport=_Active _Mode=_Shaded</entry>
        <entry key="CtrlShiftC">! _Line</entry>
        <entry key="F4" />
        <entry key="CtrlAltQ">_Say &quot;a &amp; b&quot;</entry>
        <entry key="F20">_Line</entry>
        <entry key="Shift.">_Line</entry>
      </child>
      <child key="AliasList">
        <entry key="AliasDictionary">
          <dictionary>
            <value key="BD">'_BooleanDifference</value>
            <value key="F1">_Line</value>
          </dictionary>
        </entry>
      </child>
    </child>
  </settings>
</settings>)";
  auto r = readRhinoKeys(xml);
  REQUIRE(r.keys.size() == 4);
  CHECK(r.keys[1] == std::pair<std::string, std::string>{"Ctrl+Shift+C", "! _Line"});
  CHECK(r.keys[2] == std::pair<std::string, std::string>{"F4", ""});
  CHECK(r.keys[3].second == "_Say \"a & b\"");
  CHECK(r.unread == std::vector<std::string>{"F20", "Shift."});
  REQUIRE(r.aliases.size() == 2);
  CHECK(r.aliases[0].first == "bd");
  // The same as Windows often writes it: two bytes a letter.
  std::string wide = "\xFF\xFE";
  for (char c : xml) wide += c, wide += '\0';
  CHECK(readRhinoKeys(wide).keys == r.keys);
  // Cut off in the middle: what is whole is read.
  for (std::size_t n = 0; n < xml.size(); n += 7) CHECK(readRhinoKeys(xml.substr(0, n)).keys.size() <= 4);
}

TEST_CASE("Rhino's options and short names as text") {
  auto r = readRhinoKeys("[General]\r\nF2=x\r\n[Options\\Shortcut Keys]\r\n\"CtrlF5\"=\"! _Move\"\r\nF6=_Line\r\n[Aliases]\r\nZE='_Zoom _Extents\r\n");
  REQUIRE(r.keys.size() == 2);
  CHECK(r.keys[0] == std::pair<std::string, std::string>{"Ctrl+F5", "! _Move"});
  REQUIRE(r.aliases.size() == 1);
  CHECK(r.aliases[0].second == "'_Zoom _Extents");
  r = readRhinoKeys("ZE '_Zoom _Extents\nm ! _Move\nCOff '_CurvatureGraphOff\n\n");
  CHECK(r.keys.empty());
  REQUIRE(r.aliases.size() == 3);
  CHECK(r.aliases[2].first == "coff");
  r = readRhinoKeys("Shortcut\tMacro\nCtrl+Shift+A\t! _Line\nCtrl + F2 _Move\nF3\t'_Zoom\n");
  REQUIRE(r.keys.size() == 3);
  CHECK(r.keys[1] == std::pair<std::string, std::string>{"Ctrl+F2", "_Move"});
  CHECK(r.aliases.empty());
  r = readRhinoKeys("Ctrl+Shift+PageUp '_TiltView _Left\nTab '_SubDDisplayToggle\nCtrl+1 ! _AutoAlignCPlane _L _Enter\nShift+Home '_CPlane _Undo\n");
  REQUIRE(r.keys.size() == 4);
  CHECK(r.keys[0] == std::pair<std::string, std::string>{"Ctrl+Shift+PageUp", "'_TiltView _Left"});
  CHECK(r.keys[1].first == "Tab");
  CHECK(r.keys[2] == std::pair<std::string, std::string>{"Ctrl+1", "! _AutoAlignCPlane _L _Enter"});
  CHECK(r.aliases.empty());
  CHECK(readRhinoKeys("").empty());
}

TEST_CASE("Rhino's macros in this program's words") {
  CHECK(line("'_Zoom _Extents") == "Zoom Extents");
  CHECK(line("! _Line") == "Line");
  CHECK(line("!_SelNone _Move") == "SelNone; Move");
  CHECK(line("'_SetDisplayMode _Viewport=_Active _Mode=_Shaded") == "SetDisplayMode Shaded");
  CHECK(line("'_SetDisplayMode _Shaded") == "SetDisplayMode Shaded");
  CHECK(line("'-_Osnap _Point _Enter") == "Osnap Point; Enter");           // Point is the snap here
  CHECK(line("_SelNone _SelCrv _Delete") == "SelNone; SelCrv; Delete");
  CHECK(line("_Line _Pause _Pause _SelLast _Move") == "Line Pause; Pause; SelLast; Move");
  CHECK(line("! _Rotate _Pause 90") == "Rotate Pause; 90");
  CHECK(line("_Move 0,0,0 -5,0,0") == "Move 0,0,0 -5,0,0");
  CHECK(line("_Loft _Enter _SelLast") == "Loft; Enter; SelLast");
  CHECK(line("_PointsOff _Enter") == "PointsOff");
  CHECK(line("_Move _Vertical=_Yes") == "Move Vertical=Yes");
  CHECK(line("_Polyline _MultiPause _SelLast") == "Polyline Pause; MultiPause; SelLast");
  // Words of an option that are commands as well.
  CHECK(line("! _SetView _World _Perspective _CPlane _World _Top") == "SetView World Perspective; CPlane World Top");
  CHECK(line("! _Select _Pause _CPlane _Object _SetView _CPlane _Bottom -ViewportProperties _Projection _Parallel EnterEnd _Make2D") ==
        "Select Pause; CPlane Object; SetView CPlane Bottom; ViewportProperties Projection Parallel; Make2D");
  CHECK(line("! _AutoAlignCPlane _L _Enter") == "AutoAlignCPlane L");
  CHECK(line("! _AutoAlignCPlane _Mode _C") == "AutoAlignCPlane Mode C");
  CHECK(line("! _PrintDisplay _State _Toggle") == "PrintDisplay Toggle");
  CHECK(line("_Rectangle_Center") == "Rectangle Center");
  CHECK(line("_DocumentPropertiesPage _ AnnotationStyles") == "DocumentPropertiesPage AnnotationStyles");
  CHECK(line("'_CURVE") == "CURVE");
  CHECK(line("C") == "C");
  CHECK(fromRhinoMacro("_Frobnicate _Now", known).missing == "Frobnicate");
  CHECK(fromRhinoMacro("! _Line", known).missing.empty());
  CHECK(fromRhinoMacro("_NoEcho _-RunScript (Main)", known).missing == "a script");
}
