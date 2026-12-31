// Shared between the files of the tool box.
#pragma once

#include <akriti/ai/toolbox.hpp>
#include <akriti/draft/engine.hpp>

#include <string>
#include <vector>

namespace ak::ai::detail {

std::string lower(std::string s);
double round6(double v);
json vec(const Vec3& p);
json boxJson(const BBox& b);                                  // [[x,y,z],[x,y,z]], null when empty

std::string str(const json& a, const char* k, const std::string& def = {});
bool flag(const json& a, const char* k, bool def = false);
double number(const json& a, const char* k, double def, double lo, double hi);

std::string extensionOf(const std::string& path);
std::string base64Text(const std::vector<std::uint8_t>& bytes);
std::vector<std::uint8_t> fromBase64(const std::string& text);
bool has(const std::vector<std::string>& v, const std::string& ext);
FileUse fileUse(bool write, const std::string& path);
bool isDrawingFile(const std::string& path);                  // .dwg, .dxf, .akd: opened on the 2D side

enum class Kind { Model, View, File, Refused };
// What a 3D command does, judged by what it is and not one by one, so that a command added later
// that names a file still asks the person.
Kind kindOf(const CommandDef& d, std::string& why);
bool namesFile(const std::string& prompt);   // the prompt asks for a file or folder, by whole words
bool writesFiles(const CommandDef& d);       // a command whose file is one it writes, by its name
const CommandDef* findCommand(const std::string& name);       // also finds "-Layout" for "Layout"
std::string nearNames(const std::string& name);
FileUse fileOfCommand(const CommandDef& d, const std::vector<std::string>& texts);
std::string usage(const CommandDef& d, Document* doc = nullptr);   // cad.Box([x,y,z] First corner, ...); with a document also its options
std::string findCommands(const std::string& words, Document& doc);  // one line each

// "#5", "#5.f2", "#5.e3" to an id commands take, and back.
ObjectId refOf(const Document& d, const std::string& ref);
std::string refText(ObjectId id);
std::string ranges(const std::vector<std::uint64_t>& ids, char mark);   // "#5-9 #12"

// ---- the 2D drawing (toolbox_draft.cpp)
// Why a script may not run this one; empty = it may.
BBox modelBox(const Document& d);                              // of the model, also while a page is open
json tidy(double v);
std::string closeNames(const std::string& w, const std::vector<std::string>& all);   // those one or two letters away
std::string draftUsage(const std::string& name);              // the name and what it asks first
std::string draftRefused(const draft::Command& c);
struct DraftRun { std::vector<draft::Id> made; std::string said; };
// Runs one command, answers given one by one: numbers, texts, points, objects ({"$o":"d5"}), lists of them, null = Enter.
DraftRun draftCall(Host& h, const std::string& name, const json& args);
json draftGet(Host& h, const std::string& ref, const std::string& key);
void draftSet(Host& h, const std::string& ref, const std::string& key, const json& v);
json draftObjects(Host& h, const json& filter);
json draftSummary(Host& h);
std::string draftRefused(const draft::Command& c);            // why an AI may not run it; empty when it may
DraftRun draftType(Host& h, const std::string& line);         // as typed at the command line; `said` holds questions and answers
json draftShapes(Host& h, const json& list);
json draftLoops(Host& h, const json& list, const json& options);
json draftUnused(Host& h);
void draftLayer(Host& h, const std::string& name, const json& o);
void draftSpace(Host& h, const std::string& name);

// ---- Structural steel (toolbox_steel.cpp)
json steelQuery(Document& d, const std::string& what, const json& args);
json steelSummary(const Document& d);                          // for get_model; null when there is no steel
std::string steelHelp(const std::string& words);             // find('steel ...')

}  // namespace ak::ai::detail
