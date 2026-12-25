// Shilpi's link to Lapin (lapinbim.com, MIT): the open Lapin's engine takes JSON calls over a
// WebSocket on 127.0.0.1. Shilpi only talks to it and carries none of its code.
#pragma once

#include <cstddef>
#include <memory>
#include <string>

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

// Adds the SendToLapin and GetFromLapin commands (once).
void registerLapinCommands();

}  // namespace ak::link
