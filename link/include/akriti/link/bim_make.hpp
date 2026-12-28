// Task D: any 3D object as a BIM element that stays linked (bim_make.cpp), and chosen layers shown
// in BIM as a grey, locked background (bim_background.cpp).
//
// Two kinds of link, told apart by the object's "bim.owner":
//  - "bim": a simple wall, slab, column or beam, sent as a real Lapin element (SendToLapin) and
//    edited in the BIM screen from then on; the original is hidden.
//  - "shilpi": any other shape. It stays in 3D and is edited only there; the element's body is
//    replaced under the same id when the object changes, so tags and schedule rows stay. A move
//    or turn made in BIM is carried back to the object; its shape never is.
#pragma once

#include <akriti/link/lapin.hpp>

#include <string>
#include <vector>

namespace ak::link {

struct BimLinkReport {
  int updated = 0;  // bodies replaced because the object changed
  int moved = 0;    // objects moved to follow their element
  std::vector<std::string> goneIn3d;  // elements whose object was deleted
  std::vector<ObjectId> goneInBim;    // objects whose element was deleted
  std::vector<std::string> notes;     // what could not be done, to tell the person
  bool gone() const { return !goneIn3d.empty() || !goneInBim.empty(); }
};

// Brings the engine's linked elements and the document's linked objects into step. Deletes nothing
// on either side; what was deleted on one side is listed.
BimLinkReport syncBimLinks(LapinEngine& lapin, Document& doc);

// The answer to "deleted on one side": remove the other side too, or keep it and drop the link
// (an element stays in BIM as it is; an object stays in 3D, shown again if it was hidden).
void settleBimLinks(LapinEngine& lapin, Document& doc, const BimLinkReport& report, bool remove);

// Whether the document has anything linked or a background: what BIM must be told of when opened.
bool hasBimLinks(const Document& doc);

// The IFC class Design Studio suggests for an object, from its shape.
std::string suggestBimClass(const Document& doc, const Object& o);

// The layers chosen for the background, by full name ("Parent::Child").
std::vector<std::string> bimBackgroundLayers(const Document& doc);
void setBimBackgroundLayers(Document& doc, const std::vector<std::string>& layers);
// What is on those layers as DXF text in millimetres: surfaces as 3DFACE, curves as LINE. Empty: nothing.
std::string bimBackgroundDxf(const Document& doc);
// Puts the background in the engine's model, replacing the one there. False: there is none.
bool showBimBackground(LapinEngine& lapin, const Document& doc);
// Takes it out again, so that the file's model and the 3D view never hold a second copy.
bool hideBimBackground(LapinEngine& lapin);

// Adds MakeBimElement, BimUpdate, BimDeleteGone, BimKeepGone and BimBackground (once).
// registerLapinCommands does it; registerBimMakeCommands is the same call under this name.
void addBimMakeCommands();
void registerBimMakeCommands();

}  // namespace ak::link
