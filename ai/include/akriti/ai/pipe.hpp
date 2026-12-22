// Akriti: a connection between programs on this computer, for one signed-in user.
//
// Windows uses a named pipe, other systems a Unix socket. Neither can be reached
// from another computer or from a web page, and only the same user can open them.
// Messages are lines of UTF-8 text without line breaks (Akriti sends JSON).
//
// Nothing here knows about AI: any helper program can talk to the app this way.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace ak::pipe {

// The program at the other end, as the operating system reports it (not as it says itself).
struct Peer {
  std::uint64_t id = 0;        // one connection
  unsigned long pid = 0;
  std::string program;         // full path of the connected program
  std::string launcher;        // full path of the program that started it, shells skipped
};

// Several copies of the app may run at once: each takes the first free slot of a channel.
constexpr int kSlots = 8;
constexpr std::size_t kMaxLine = 64u << 20;

class Server {
 public:
  struct Impl;
  // Both run on background threads.
  using OnLine = std::function<void(const Peer&, const std::string&)>;
  using OnClose = std::function<void(const Peer&)>;

  Server();
  ~Server();  // stops
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  // `channel` is a short name such as "akriti-ai". False when no slot is free; error() says why.
  bool start(const std::string& channel, OnLine onLine, OnClose onClose = {});
  void stop();
  bool running() const;
  bool send(std::uint64_t peer, const std::string& line);
  void drop(std::uint64_t peer);
  int slot() const;
  std::string error() const;

 private:
  std::unique_ptr<Impl> impl_;
};

class Client {
 public:
  struct Impl;
  ~Client();
  // Null when nothing (or something that is not run by this user) listens on that slot.
  static std::unique_ptr<Client> connect(const std::string& channel, int slot);
  bool send(const std::string& line);
  enum class Got { Line, Timeout, Closed };
  Got receive(std::string& line, int timeoutMs);  // timeoutMs < 0 waits for ever
  void close();                                   // wakes a waiting receive()

 private:
  explicit Client(std::unique_ptr<Impl> i);
  std::unique_ptr<Impl> impl_;
};

// "C:\Users\x\AppData\Local\AnthropicClaude\app-1.2.3\claude.exe" -> the same without the
// version folder, so an update of a program does not make it look like another one.
std::string programKey(const std::string& path);
// "claude.exe" -> "claude"
std::string programName(const std::string& path);

}  // namespace ak::pipe
