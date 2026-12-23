#include <akriti/ai/window.hpp>

#include <akriti/ai/tool_list.hpp>

namespace ak::ai {

std::unique_ptr<pipe::Client> findWindow() {
  std::unique_ptr<pipe::Client> found;
  double best = 1e300;
  for (int i = 0; i < pipe::kSlots; ++i) {
    auto c = pipe::Client::connect(kChannel, i);
    if (!c || !c->send(R"({"type":"hello"})")) continue;
    std::string l;
    if (c->receive(l, 2000) != pipe::Client::Got::Line) continue;
    const json h = json::parse(l, nullptr, false);
    if (!h.is_object() || !h.contains("app") || h["app"] != "akriti") continue;
    const double since = h.contains("since_used") && h["since_used"].is_number() ? h["since_used"].get<double>() : 1e299;
    if (since < best) best = since, found = std::move(c);
  }
  return found;
}

}  // namespace ak::ai
