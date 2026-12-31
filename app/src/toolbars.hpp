#pragma once
// The toolbars of the 3D and BIM screens: what is on them, which stand together as tabs, and where. A user
// can move, float, hide, change and add them; that is kept in toolbars.json beside the other settings.
// Nothing here draws (toolbars_ui.cpp does).
#include <string>
#include <utility>
#include <vector>

namespace ak::app {

// A button: `left` runs on a click and `right` on a right click. "|" leaves a gap, and in the named layout starts
// a group whose title is the gap's `tip`.
struct Tool {
  std::string left, right;
  std::string icon, tip;                     // the picture of another command; own words for the tip
  std::vector<Tool> more{};                  // its relatives, in a flyout
  bool big = false;                          // in the named layout: large, its name below
  std::string name{};                        // own words for the button, in place of the usual ones
  bool gap() const { return left == "|"; }
  bool operator==(const Tool&) const = default;
};
struct Toolbar {
  std::string name;
  std::vector<Tool> tools;
  bool own = false;                          // made or changed by the user
};
enum class Edge { Top, Left, Right, Bottom, Float };
struct Spot { float x = 0, y = 0; bool operator==(const Spot&) const = default; };
// Toolbars that share a place, one of them open.
struct BarGroup {
  std::vector<std::string> bars;
  int open = 0;
  Edge edge = Edge::Top;
  Spot pos, size;                            // of a floating one, in the interface's own unit
  const std::string& current() const { static const std::string none; return bars.empty() ? none : bars[std::size_t(open)]; }
};

constexpr const char* kWrapSide = "Wrap tools";   // the set whose settings stand on the left in place of its buttons
constexpr float kSideNames = 100, kSideIcons = 74, kSideUsual = 116;

struct BarLayout {
  std::vector<Toolbar> bars;
  std::vector<BarGroup> groups;
  bool locked = false;                       // nothing can be dragged by accident
  float button = 32;                         // size of a button
  bool follow = true;                        // the left side shows what makes things for the picked tab
  std::string picked;                        // the tab picked last
  bool named = false;                        // a ribbon with the tools' names, and names on the left side
  float side = 116;                          // width of the left side there; names from kSideNames on
  float wrap = 268;                          // and while the Wrap tab is picked, for its settings

  Toolbar* find(const std::string& name);    // by its start, any case
  const Toolbar* find(const std::string& name) const { return const_cast<BarLayout*>(this)->find(name); }
  std::pair<int, int> where(const std::string& name) const;   // group and place in it; -1 when hidden
  bool shown(const std::string& name) const { return where(name).first >= 0; }
  // The toolbar whose buttons stand in that group's place: its open one, or in place of "Main" the set
  // that goes with the picked tab.
  std::string shownIn(const BarGroup& g) const;
  void pick(int group, int tab);             // a tab was clicked

  void open(const std::string& name);        // to the front; a hidden one comes back
  void hide(const std::string& name);
  void join(const std::string& name, int group, int place);   // as a tab of that group
  void place(const std::vector<std::string>& names, Edge edge, Spot pos = {}, Spot size = {});   // as a group of its own
  void dockGroup(int group, Edge edge);
  void mergeGroup(int from, int into, int place);

  Toolbar& add(const std::string& name);     // a new empty one; the name is made unique
  bool rename(const std::string& name, const std::string& to);
  void remove(const std::string& name);      // one of the user's own goes; a standard one is as it was
  void insert(const std::string& bar, int at, Tool t);
  Tool take(const std::string& bar, int at);

  std::string text() const;                  // JSON
  bool read(const std::string& text, const BarLayout& standard);   // false and unchanged when it makes no sense

 private:
  void tidy();
};

BarLayout standardBars(bool bim, bool named = false);
BarLayout structuralBars(bool named);
std::string sideOf(const std::string& tab);          // the set that goes with a tab, "" for most
std::string tabOf(const std::string& set, bool named = false);   // and the other way round
bool isSideSet(const std::string& name);
std::string standardPlace(const std::string& name);   // "" when the bar is not one of Akriti's own

}  // namespace ak::app
