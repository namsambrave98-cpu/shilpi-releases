// Numbering: equal parts get one mark, and so do equal assemblies. Parts are compared by the
// geometry they end up with (their surface and their drilled holes) within a tolerance, turned
// every way a piece can be turned in the hand. Mirror images never match.
#pragma once

#include <akriti/document.hpp>
#include <akriti/steel/assembly.hpp>
#include <akriti/steel/model.hpp>

#include <map>
#include <set>
#include <string>
#include <vector>

namespace ak::steel {

struct NumberChange {
  ObjectId id = kNoObject;
  bool assembly = false;
  std::string before, after;       // marks as written, "" for none
};
struct NumberResult {
  std::vector<NumberChange> changes;
  int partMarks = 0, assemblyMarks = 0;  // distinct marks in the model afterwards
};

// Numbers what is new or changed (or, with `only`, those objects). With `preview` nothing is written.
NumberResult number(Document& doc, const std::vector<ObjectId>& only = {}, bool preview = false);
// Takes the marks off (empty: every part) and forgets the numbers used.
void clearNumbers(Document& doc, const std::vector<ObjectId>& only = {});
// Gives one part's mark (and every equal part's) another number. Throws if it is taken.
void changeNumber(Document& doc, ObjectId part, int number, bool assembly);

struct Marks {
  std::string part, assembly;      // "b/1001", "B/1"; empty when never numbered
  bool partCurrent = false, assemblyCurrent = false;
  std::string shownPart() const { return part.empty() ? "(?)" : partCurrent ? part : part + " (?)"; }
  std::string shownAssembly() const { return assembly.empty() ? "(?)" : assemblyCurrent ? assembly : assembly + " (?)"; }
};
std::map<ObjectId, Marks> marks(const Document& doc);
// True when every part and assembly has an up to date mark.
bool numbered(const Document& doc);

}  // namespace ak::steel
