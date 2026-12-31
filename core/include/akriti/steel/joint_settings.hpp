// Saved settings of a component, as Tekla's attribute files are used: a name, the typed
// fields, one small file for each in the person's settings folder, and a copy in every model
// that used it.
#pragma once

#include <akriti/document.hpp>

#include <map>
#include <string>
#include <vector>

namespace ak::steel {

using JointValues = std::map<std::string, std::string>;

// "standard" is the component's own defaults and is never written.
std::vector<std::string> savedSettings(const std::string& folder, const Document& doc, int number);
JointValues loadSettings(const std::string& folder, const Document& doc, int number, const std::string& name);
void saveSettings(const std::string& folder, int number, const std::string& name, const JointValues& values);
// Keeps a copy in the model, so that the file has what it was made with.
void rememberSettings(Document& doc, int number, const std::string& name, const JointValues& values);

// Sets the fields named in `keys` on every component of this number among `ids`, from
// `values`; a field with no value there goes back to the default. One undo step. Returns how
// many components changed.
int applyToJoints(Document& doc, const std::vector<ObjectId>& ids, int number, const JointValues& values,
                  const std::vector<std::string>& keys);

}  // namespace ak::steel
