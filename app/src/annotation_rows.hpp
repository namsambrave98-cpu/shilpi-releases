// Annotation styles and the settings of dimensions, shown the same on the drafting screen and in the model.
#pragma once

#include <akriti/annotation.hpp>

#include <imgui.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace ak::app::notes {

// A list of styles somewhere, and what can be done with it. Anything may throw; the message goes to `say`.
struct StyleBook {
  std::function<std::vector<AnnotationStyle>()> list;             // settings that differ from the standard ones
  std::function<std::string()> current;
  std::function<void(const std::string&)> use;                    // for new ones from now on
  std::function<void(const AnnotationStyle&)> put;                // adds it, or changes the one of its name
  std::function<void(const std::string&, const std::string&)> rename;
  std::function<void(const std::string&)> remove;
  std::function<void(const std::string&)> say;
  std::function<void()> bring;         // from another file; without it there is no button
};
struct StyleState {
  std::string selected, typed;
  bool renaming = false;
  std::map<std::string, std::string> typing;
};
// The inside of the Annotation styles window: the list, a sample drawn with the style, every setting.
void styleBody(const StyleBook& book, StyleState& s, float u);

// Which settings mean something for a kind of annotation ("Linear", "Radius" ...), by group; those
// that `own` says yes to are set for this one and can be taken back.
void settingRows(const std::string& kind, std::map<std::string, std::string>& typing, const std::function<std::string(const std::string& key)>& value,
                 const std::function<bool(const std::string& key)>& own, const std::function<void(const annotation::StyleField&, const std::string& value)>& change,
                 const std::function<void(const annotation::StyleField&)>& back);

// A part with dimensions in this style, in a box of this size.
void sample(const AnnotationStyle& style, ImVec2 size);

}  // namespace ak::app::notes
