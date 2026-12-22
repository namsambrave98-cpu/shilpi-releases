// Akriti link: a small local connection for programs on this computer.
//
// The listener only ever binds to 127.0.0.1, so nothing outside the computer can
// reach it, and it takes any free port. Traffic is a run of frames, each a JSON
// text with an optional block of bytes (geometry as .3dm):
//
//   "AKL1"  u32 length of the JSON  u32 length of the bytes  JSON  bytes
//
// Numbers are little-endian. Who may connect is up to the user of this class: see
// grasshopper.hpp, which asks for a key kept in the user's own profile folder.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ak::link {

struct Frame {
  std::string json;
  std::vector<std::uint8_t> bytes;
};

inline constexpr std::size_t kMaxJson = 64u << 20;    // 64 MB
inline constexpr std::size_t kMaxBytes = 1024u << 20;  // 1 GB

// Header and JSON of a frame, ready to send before its bytes. Throws when too large.
std::string frameHead(const Frame& f);

// One open connection. Reading and writing may happen on two different threads.
class Connection {
 public:
  ~Connection();
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;

  // Blocks until a whole frame is in. False when the other side closed, sent
  // something that is not a frame, or nothing came for `timeoutMs` (0 = wait on).
  // `limit` caps the whole frame: keep it small until the other side is known.
  bool read(Frame& out, int timeoutMs = 0, std::size_t limit = kMaxJson + kMaxBytes);
  bool write(const Frame& f);
  // Ends reads and writes in progress on other threads. Safe to call twice.
  void close();

  // Connect to a program on this computer. Null when nothing listens there.
  static std::shared_ptr<Connection> open(int port);

 private:
  friend class Listener;
  struct Impl;
  explicit Connection(std::unique_ptr<Impl> i);
  std::unique_ptr<Impl> d_;
};

class Listener {
 public:
  Listener();  // binds 127.0.0.1 on a free port; throws std::runtime_error
  ~Listener();
  Listener(const Listener&) = delete;
  Listener& operator=(const Listener&) = delete;
  int port() const;
  // Waits up to `timeoutMs` for a connection; null when none came or after close().
  std::shared_ptr<Connection> accept(int timeoutMs);
  void close();

 private:
  struct Impl;
  std::unique_ptr<Impl> d_;
};

// Random text for keys, from the system's own random source (32 bytes as hex).
std::string randomKey();
// Compares without giving away how much matched.
bool sameKey(const std::string& a, const std::string& b);

// Writes a file only this user can read, whole or not at all.
bool writePrivateFile(const std::string& path, const std::string& text);
// The folder for Akriti's own files on this computer (AKRITI_HOME when set), made if needed.
std::string userFolder();

}  // namespace ak::link
