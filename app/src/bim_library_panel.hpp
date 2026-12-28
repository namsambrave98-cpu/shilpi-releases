// The BIM library's panel beside Lapin's window: search by name, open a category, and Place puts that
// one item into the project (link/bim_library.hpp). No pop-ups: Lapin's window would have to hide.
#pragma once

#include <akriti/link/bim_library.hpp>

#include <functional>
#include <string>
#include <vector>

struct ImGuiViewport;

namespace ak::app {

class BimLibraryPanel {
 public:
  void open(const std::string& folder);  // reads the library afresh
  void close() { shown_ = false; }
  // Temporary, for pictures only: what a person would type and pick.
  void demoSearch(const std::string& text);
  void demoChoose(const std::string& part);
  void demoPlace() { demoPlace_ = true; }
  bool shown() const { return shown_; }
  const std::string& folder() const { return folder_; }

  struct Frame {
    float width = 0;         // how much of the right edge it took
    bool clicked = false;    // the keyboard is wanted here
    bool manage = false;     // the window that installs and removes the library was asked for
  };
  // `add` puts one item in and answers what to tell the person.
  Frame draw(const ImGuiViewport* viewport, const std::function<std::string(const link::LibraryItem&)>& add);

 private:
  void filter();

  bool shown_ = false;
  std::string folder_, said_;
  char search_[96] = {};
  std::vector<link::LibraryItem> items_;
  std::vector<std::pair<std::string, std::vector<std::size_t>>> groups_;  // what the search leaves, by category
  std::size_t chosen_ = std::size_t(-1);
  bool demoPlace_ = false;
};

}  // namespace ak::app
