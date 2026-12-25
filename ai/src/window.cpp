#include <akriti/ai/window.hpp>

#include <akriti/ai/tool_list.hpp>

namespace ak::ai {

namespace {

// The window on a slot, and the seconds since the person used it. Null when none answers.
std::unique_ptr<pipe::Client> greet(int slot, double& since) {
  auto c = pipe::Client::connect(kChannel, slot);
  if (!c || !c->send(R"({"type":"hello"})")) return nullptr;
  std::string l;
  if (c->receive(l, 2000) != pipe::Client::Got::Line) return nullptr;
  const json h = json::parse(l, nullptr, false);
  if (!h.is_object() || !h.contains("app") || h["app"] != "akriti") return nullptr;
  since = h.contains("since_used") && h["since_used"].is_number() ? h["since_used"].get<double>() : 1e299;
  return c;
}

}  // namespace

std::unique_ptr<pipe::Client> findWindow() {
  std::unique_ptr<pipe::Client> found;
  double best = 1e300, since = 0;
  for (int i = 0; i < pipe::kSlots; ++i)
    if (auto c = greet(i, since); c && since < best) best = since, found = std::move(c);
  return found;
}

std::vector<std::pair<int, std::unique_ptr<pipe::Client>>> findWindows(const std::set<int>& have) {
  std::vector<std::pair<int, std::unique_ptr<pipe::Client>>> out;
  double since = 0;
  for (int i = 0; i < pipe::kSlots; ++i)
    if (!have.count(i))
      if (auto c = greet(i, since)) out.emplace_back(i, std::move(c));
  return out;
}

}  // namespace ak::ai
