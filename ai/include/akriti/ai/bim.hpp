// The BIM model for the AI tools and the command line. Lapin's engine holds it: the one of the BIM
// screen when that is open on the file, else one started without a window.
#pragma once

#include <akriti/ai/tool_list.hpp>  // json
#include <akriti/document.hpp>
#include <akriti/link/lapin.hpp>

#include <memory>
#include <string>
#include <vector>

namespace ak::proc {
class Child;
}

namespace ak::ai {

// The add-on's folder (lapin-host and resources/); empty when it is not installed. SHILPI_BIM names one.
std::string bimEngineFolder();

struct PictureRequest;

// Lapin's engine without a window, holding one BIM model. It ends with this object.
class BimEngine {
 public:
  // Throws std::runtime_error saying why there is none.
  static std::unique_ptr<BimEngine> start();
  ~BimEngine();
  link::BimSync& sync() { return *sync_; }
  int port() const { return port_; }

 private:
  struct Running;
  BimEngine();
  std::unique_ptr<Running> run_;
  std::unique_ptr<link::BimSync> sync_;
  int port_ = 0;
};

// Why a program may not make this call for itself; empty when it may. These are Lapin's own rules for
// a guest: nothing that names a file, reaches the network or runs a project's scripts.
std::string bimRefused(const std::string& method, const json& params);

json bimCall(link::LapinEngine& engine, const std::string& method, const json& params = json::object());
// Storeys, element counts and types.
json bimSummary(link::LapinEngine& engine);
// The elements, narrowed by {class, storey (id or name), name}.
json bimObjects(link::LapinEngine& engine, const json& filter);
// Commands and queries that fit these words, one a line, with their arguments.
std::string bimFind(link::LapinEngine& engine, const std::string& words, bool all);
// A picture of a floor's plan (its name; empty: the first one) or of a view the BIM model keeps: a plan, a section, an elevation, a diagram.
std::vector<std::uint8_t> bimPicture(link::LapinEngine& engine, const std::string& name, const PictureRequest& q);
// How one command is called; empty when there is no such command.
std::string bimUsage(link::LapinEngine& engine, const std::string& command);

// Takes the engine's model into the document: its bytes, and the 3D solids and plans that show it.
bool bimTake(link::BimSync& sync, Document& doc);
// The document's BIM model as IFC, written by Lapin.
void bimExportIfc(const Document& doc, const std::string& path);
// A BIM model and no BIM objects of Design Studio's own: its IFC is the one Lapin writes.
bool bimOnly(const Document& doc);

}  // namespace ak::ai
