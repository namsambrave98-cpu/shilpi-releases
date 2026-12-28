// Design Studio's link to Lapin (lapinbim.com, MIT): the open Lapin's engine takes JSON calls over a
// WebSocket on 127.0.0.1. Design Studio only talks to it and carries none of its code.
#pragma once

#include <akriti/document.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ak::link {

// A small WebSocket client for this computer only (no TLS, no extensions).
class LapinSocket {
 public:
  // Connects and does the handshake; nullptr when nothing there answers as a WebSocket.
  static std::unique_ptr<LapinSocket> open(int port, int timeoutMs);
  ~LapinSocket();
  LapinSocket(const LapinSocket&) = delete;
  LapinSocket& operator=(const LapinSocket&) = delete;

  bool send(const std::string& text);
  // The next whole message, text or binary. false: closed, broken, too large or nothing in time.
  bool receive(std::string& out, int timeoutMs);

 private:
  struct Impl;
  explicit LapinSocket(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> d_;
};

// The JSON of one engine message: the header of an "LPF1" frame, or the text message as it is.
std::string lapinMessage(const std::string& message);

std::string base64(const void* data, std::size_t size);

// One Lapin engine on this computer. Every call throws std::runtime_error when it fails.
class LapinEngine {
 public:
  // nullptr when no Lapin engine answers on that port.
  static std::unique_ptr<LapinEngine> connect(int port, int timeoutMs = 300);
  ~LapinEngine();

  struct State {
    bool dirty = false;
    std::string path;  // the open project's file, empty for a new one
    int elements = 0;  // things standing on a storey
    std::vector<std::pair<std::string, double>> storeys;  // name, elevation in metres
  };
  State state();
  // Any call of the engine: `params` and the answer are JSON.
  std::string call(const std::string& method, const std::string& params);
  // Every node of the model, as a JSON array.
  std::string nodes();
  void fresh();                             // a new, empty project
  void open(const std::string& file);       // a .lapin file
  void save(const std::string& file);
  int exportStep(const std::string& file);  // every element as STEP; the number of solids
  // IFC bytes into the open project; returns what to tell the person.
  std::string importIfc(const std::string& bytes, std::vector<std::string>& notes);

 private:
  struct Impl;
  explicit LapinEngine(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> d_;
};

// Keeps one BIM model (the bytes of a .lapin project) and the project open in an engine in step.
// The engine works on a file of its own, `workFile`; Design Studio's file holds the bytes.
class BimSync {
 public:
  BimSync(std::unique_ptr<LapinEngine> engine, std::string workFile);
  // Opens this model in the engine; a new project when there is none.
  void load(const std::string* model);
  // The model's bytes when they differ from what was last loaded or pulled, else nothing.
  std::optional<std::string> pull();
  LapinEngine& engine() { return *engine_; }
  const std::string& workFile() const { return file_; }

 private:
  std::unique_ptr<LapinEngine> engine_;
  std::string file_;
  std::string last_;  // the bytes both sides agree on
};

// What SendToLapin writes on a Design Studio object it has sent, the link from it to its BIM element:
// the element's id (its GlobalId), the object it was written on (a copy carries it too, and is not
// linked), and who owns the shape now ("bim": a real element, edited there; "shilpi": a shape).
inline constexpr const char* kElementKey = "bim.element";
inline constexpr const char* kSourceKey = "bim.source";
inline constexpr const char* kOwnerKey = "bim.owner";

// How the app gets SendToLapin an engine that holds the open file's model (`port` returns 0 when
// there is none), and takes the model back afterwards. Without them Lapin's usual ports are tried.
void setLapinHooks(std::function<int()> port, std::function<void()> done);
// Hooks for the time of one call; returns those there were.
std::pair<std::function<int()>, std::function<void()>> swapLapinHooks(std::function<int()> port, std::function<void()> done);
// For a command that changes BIM: the engine the hooks name (null when none answers), and telling
// them afterwards that the model changed.
std::unique_ptr<LapinEngine> commandEngine();
void commandEngineChanged();

// A shape as the triangles Lapin's calls take (element.createBody, a part's mesh body): millimetres,
// corners shared, faces outwards. Empty for what has no surface.
struct Triangles {
  std::vector<double> vertices;  // x, y, z
  std::vector<int> corners;      // three to a triangle
};
Triangles lapinTriangles(const Document& doc, const Object& o);

// Work to run when Design Studio has opened the file's model in Lapin, and before it takes it back on
// leaving the BIM screen. Added once, at start-up; each gets the engine and the open document.
using BimStep = std::function<void(LapinEngine&, Document&)>;
void onBimOpen(BimStep step);
void onBimLeave(BimStep step);
// The same, after all the others: for what reads the model once it has its last changes (the floor plans).
void onBimLeaveLast(BimStep step);
void runBimOpen(LapinEngine& engine, Document& doc);
void runBimLeave(LapinEngine& engine, Document& doc);

// Adds the SendToLapin command (once).
void registerLapinCommands();

}  // namespace ak::link
