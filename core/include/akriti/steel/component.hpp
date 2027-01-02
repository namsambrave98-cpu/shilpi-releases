// Numbered components (connections and details). Each is a function from its inputs and
// settings to a list of things it makes, each under a key, plus cuts to its inputs. Solving
// again gives the same keys, so ids, marks and drawings stay.
#pragma once

#include <akriti/document.hpp>
#include <akriti/parts/part.hpp>
#include <akriti/steel/geometry.hpp>
#include <akriti/steel/model.hpp>

#include <map>
#include <string>
#include <vector>

namespace ak::steel {

// A made object may name another made object before either has an id.
inline constexpr ObjectId kMade = ObjectId(1) << 60;

struct Made {
  std::string key;
  Entity entity;
};

struct InputPart {
  ObjectId id = kNoObject;
  Entity entity;               // without this joint's own cuts
  PartData part;
  parts::Frame frame;
  double length = 0;
  parts::Section section;
};

struct JointContext {
  const Document& doc;
  const JointData& joint;
  std::vector<InputPart> in;   // main first
  // What the solve read for each field, typed or not: the dialog shows these for blank fields.
  mutable std::map<std::string, std::string> used;
  mutable std::map<std::string, std::string> unread;   // typed where a number belongs, but not one
  // The typed value of a field, else the default the component gives.
  double num(const std::string& key, double otherwise) const;
  std::string text(const std::string& key, const std::string& otherwise) const;
  bool on(const std::string& key, bool otherwise) const;
};

struct JointOutput {
  std::vector<Made> made;
  std::vector<std::pair<ObjectId, Cut>> cuts;  // cuts to input parts; key in Cut
  JointData::State state = JointData::Ok;
  std::vector<std::string> notes;
  std::map<std::string, std::string> used;
  void problem(const std::string& why) {
    if (state == JointData::Ok) state = JointData::Problem;
    notes.push_back(why);
  }
  void fail(const std::string& why) {
    state = JointData::Failed;
    notes.push_back(why);
  }
  // Returns the placeholder id of what was added.
  ObjectId add(const std::string& key, Entity e) {
    made.push_back({key, std::move(e)});
    return kMade + (made.size() - 1);
  }
};

// The bolt a beam joint starts with when none is typed (base plate anchors have their own).
inline constexpr double kJointBoltSize = 16;

struct Field {
  std::string key, label, tab, fallback;   // fallback: what a blank field means
  std::vector<std::string> choices = {};
};

struct ComponentDef {
  int number = 0;
  std::string name, group;
  std::string picks;             // what to pick, in words
  int minSecondaries = 1, maxSecondaries = 1;
  bool detail = false;           // a main part and a point
  std::vector<Field> fields;
  void (*solve)(JointContext&, JointOutput&) = nullptr;
};

const std::vector<ComponentDef>& components();
const ComponentDef* componentByNumber(int number);
// By number ("144") or words of the name ("end plate").
std::vector<const ComponentDef*> findComponents(const std::string& words);

// Solves a joint from the document as it is. The result is not applied.
JointOutput solveJoint(const Document& doc, ObjectId jointId, const JointData& joint);

}  // namespace ak::steel
