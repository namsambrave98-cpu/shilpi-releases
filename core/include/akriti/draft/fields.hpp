// Texts that work themselves out: the area of a shape, today's date, the name of the sheet.
// A field is written in a text as %<Kind ...>%, for example %<Area m2:2>% or %<Date dd/MM/yyyy>%.
// The text keeps that wording in `field` and shows the result; the objects it measures are its `sources`.
#pragma once

#include "db.hpp"

namespace ak::draft {

bool hasField(const std::string& text);                    // holds at least one %<...>%
// What the text says now. `dated`: also work out dates again, not only what depends on the drawing.
std::string workOut(const std::string& text, const MemDb& db, const Entity& host);
// Bring an object's fields up to date. True when it changed.
bool refreshFields(Entity& e, const MemDb& db, bool dates = true);

// The kinds a window can offer, with a wording to start from.
struct FieldKind { const char* name; const char* about; const char* code; bool object; };
const std::vector<FieldKind>& fieldKinds();
std::string dateText(const std::string& format);           // now, as "dd/MM/yyyy HH:mm"

}  // namespace ak::draft
