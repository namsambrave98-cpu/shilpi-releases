// History: objects made by a command while history is recorded remember the command and
// its answers; when an input changes, the command runs again and the outputs take the
// new shapes. An output changed by itself loses its history, as in Rhino.
#pragma once

#include <akriti/commands.hpp>

#include <functional>
#include <set>
#include <string>

namespace ak::history {

bool recording();
void setRecording(bool on);
bool updating();               // remake outputs when their inputs change
void setUpdating(bool on);

// Called inside a command's transaction, after it ran.
void afterCommand(Document& doc, const CommandDef& def, const std::vector<InputValue>& values, const Plane& cplane,
                  const std::vector<ObjectId>& created, const std::function<void(const std::string&)>& print);
// Remake what depends on `changed` (call inside a transaction).
void update(Document& doc, std::set<ObjectId> changed, const std::function<void(const std::string&)>& print);
// Remake every output now. Returns how many groups were remade.
int updateAll(Document& doc, const std::function<void(const std::string&)>& print);
// The objects a record reads.
std::set<ObjectId> inputsOf(const HistoryRecord& r);

}  // namespace ak::history
