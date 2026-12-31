// The AI panel's conversation, with a stand-in for the AI service.
#include <doctest.h>

#include <akriti/ai/chat.hpp>
#include <akriti/ai/secrets.hpp>

#include <chrono>
#include <thread>

using namespace ak;
using namespace ak::ai;

namespace {

struct PanelHost : Host {
  Document d;
  graph::Graph g;
  Document& doc() override { return d; }
  graph::Graph& graph() override { return g; }
  std::vector<std::uint8_t> picture(const PictureRequest&) override { return {1, 2, 3}; }
};

struct Setup {
  PanelHost host;
  Desk desk{host};
  std::vector<HttpRequest> sent;
  std::vector<HttpReply> replies;
  std::mutex m;
  Chat chat{desk, [this](const HttpRequest& r, const std::atomic<bool>& stop) {
              std::lock_guard g(m);
              sent.push_back(r);
              if (replies.empty()) return HttpReply{0, "", stop ? "stopped" : "nothing answered at that address"};
              auto x = replies.front();
              replies.erase(replies.begin());
              return x;
            }};
  Setup() { saveSecret(chat.service.keyName(), "sk-test-0123456789"); }
  void run() {
    for (int i = 0; i < 2000 && chat.working(); ++i) {
      chat.pump();
      desk.pump(i * 0.01);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK_FALSE(chat.working());
  }
  json body(std::size_t i) { return json::parse(sent.at(i).body); }
  std::string header(std::size_t i, const std::string& k) {
    for (auto& [a, b] : sent.at(i).headers)
      if (a == k) return b;
    return "";
  }
};

HttpReply claude(json content, const char* stop) { return {200, json{{"type", "message"}, {"role", "assistant"}, {"content", content}, {"stop_reason", stop}}.dump(), ""}; }
json textBlock(const char* t) { return {{"type", "text"}, {"text", t}}; }

}  // namespace

TEST_CASE("AI panel: Claude draws with the tools and answers") {
  Setup s;
  json thinking{{"type", "thinking"}, {"thinking", ""}, {"signature", "abc"}};
  json call{{"type", "tool_use"}, {"id", "t1"}, {"name", "run_script"}, {"input", {{"code", "cad.Box([0,0,0],[10,10],10)"}, {"label", "a cube"}}}};
  json look{{"type", "tool_use"}, {"id", "t2"}, {"name", "see_view"}, {"input", json::object()}};
  json first = json::array({thinking, textBlock("I'll draw it."), call, look});
  s.replies = {claude(first, "tool_use"), claude(json::array({textBlock("Done: a 10 mm cube.")}), "end_turn")};
  s.chat.say("draw a 10 mm cube");
  s.run();
  CHECK(s.host.d.objectCount() == 1);
  CHECK(s.host.d.undoLabel() == "AI: a cube");
  REQUIRE(s.sent.size() == 2);
  CHECK(s.sent[0].url == "https://api.anthropic.com/v1/messages");
  CHECK(s.header(0, "x-api-key") == "sk-test-0123456789");
  auto b = s.body(1);
  CHECK(b["model"] == "claude-opus-5-6");
  CHECK(b["output_config"]["effort"] == "medium");
  CHECK_FALSE(b.contains("temperature"));
  REQUIRE(b["messages"].size() == 3);
  CHECK(b["messages"][0] == s.body(0)["messages"][0]);
  CHECK(b["messages"][1]["content"] == first);  // sent back untouched, reasoning included
  CHECK(b["messages"][2]["content"].size() == 2);  // both answers in one message
  CHECK(b["messages"][2]["content"][0]["tool_use_id"] == "t1");
  CHECK(b["messages"][2]["content"][1]["content"][0]["type"] == "image");
  // The key goes in its header and nowhere else.
  CHECK(s.sent[1].body.find("sk-test") == std::string::npos);
  std::string shown;
  for (auto& l : s.chat.lines()) shown += l.text + "\n";
  CHECK(shown == "draw a 10 mm cube\nI'll draw it.\nRan a script: a cube\nDone: a 10 mm cube.\n");
  s.host.d.undo();
  CHECK(s.host.d.objectCount() == 0);
}

TEST_CASE("AI panel: a failed tool goes back to the AI as an error") {
  Setup s;
  json call{{"type", "tool_use"}, {"id", "t1"}, {"name", "run_script"}, {"input", {{"code", "cad.Bxo(1)"}}}};
  json odd{{"type", "tool_use"}, {"id", "t2"}, {"name", "rm_rf"}, {"input", json::object()}};
  s.replies = {claude(json::array({call, odd}), "tool_use"), claude(json::array({textBlock("Sorry.")}), "end_turn")};
  s.chat.say("x");
  s.run();
  auto r = s.body(1)["messages"][2]["content"];
  CHECK(r[0]["is_error"] == true);
  CHECK(r[1]["is_error"] == true);
}

TEST_CASE("AI panel: problems are explained and can be tried again") {
  Setup s;
  s.replies = {{401, R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key sk-test-0123456789"}})", ""}};
  s.chat.say("hello");
  s.run();
  auto last = s.chat.lines().back();
  CHECK(last.who == Chat::Line::Problem);
  CHECK(last.text.find("did not accept the key") != std::string::npos);
  CHECK(last.text.find("sk-test-0123456789") == std::string::npos);
  REQUIRE(s.chat.canRetry());
  s.replies = {claude(json::array({textBlock("Hi.")}), "end_turn")};
  s.chat.retry();
  s.run();
  CHECK(s.chat.lines().back().text == "Hi.");
  CHECK(s.body(1)["messages"].size() == 1);
  // An answer cut off while asking for a tool runs nothing and leaves the talk usable.
  json call{{"type", "tool_use"}, {"id", "t9"}, {"name", "run_script"}, {"input", {{"code", "cad.Sphere([0,0,0],5)"}}}};
  s.replies = {claude(json::array({call}), "max_tokens")};
  s.chat.say("draw");
  s.run();
  CHECK(s.host.d.objectCount() == 0);
  s.replies = {claude(json::array({textBlock("ok")}), "end_turn")};
  s.chat.say("go on");
  s.run();
  auto m = s.body(s.sent.size() - 1)["messages"];
  CHECK(m[m.size() - 2]["content"][0]["type"] == "tool_result");
  s.replies = {claude(json::array(), "refusal")};
  s.chat.say("no");
  s.run();
  CHECK(s.chat.lines().back().text.find("declined") != std::string::npos);
  forgetSecret(s.chat.service.keyName());
  s.chat.say("again");
  CHECK(s.chat.lines().back().text.find("no key") != std::string::npos);
}

TEST_CASE("AI panel: a model on this computer") {
  Setup s;
  s.chat.service = {Service::Compatible, "http://localhost:11434/v1/", "some-model", "", true};
  json call{{"id", "c1"}, {"type", "function"}, {"function", {{"name", "run_script"}, {"arguments", R"J({"code":"cad.Sphere([0,0,0],5)"})J"}}}};
  json look{{"id", "c2"}, {"type", "function"}, {"function", {{"name", "see_view"}, {"arguments", "{}"}}}};
  json bad{{"id", "c3"}, {"type", "function"}, {"function", {{"name", "run_script"}, {"arguments", "{oops"}}}};
  auto reply = [](json m) { return HttpReply{200, json{{"choices", json::array({{{"message", m}}})}}.dump(), ""}; };
  s.replies = {reply({{"role", "assistant"}, {"content", nullptr}, {"tool_calls", {call, look, bad}}}), reply({{"role", "assistant"}, {"content", "A ball."}})};
  s.chat.say("a ball");
  s.run();
  CHECK(s.host.d.objectCount() == 1);
  CHECK(s.sent[0].url == "http://localhost:11434/v1/chat/completions");
  CHECK(s.header(0, "Authorization") == "");  // the Claude key stays with Claude
  CHECK(s.header(0, "x-api-key") == "");
  auto m = s.body(1)["messages"];
  CHECK(m[0]["role"] == "system");
  CHECK(m[3]["role"] == "tool");
  CHECK(m[5]["content"].get<std::string>().find("not valid JSON") != std::string::npos);
  CHECK(m[6]["content"][1]["type"] == "image_url");
  CHECK(s.chat.lines().back().text == "A ball.");
}

TEST_CASE("AI panel: addresses and keys") {
  CHECK(addressAllowed("https://api.anthropic.com/v1"));
  CHECK(addressAllowed("http://localhost:1234/v1"));
  CHECK(addressAllowed("http://127.0.0.1:11434"));
  CHECK_FALSE(addressAllowed("http://example.com/v1"));
  CHECK_FALSE(addressAllowed("http://localhost.example.com/v1"));
  CHECK_FALSE(addressAllowed("http://localhost@example.com/v1"));
  CHECK_FALSE(addressAllowed("ftp://localhost/"));
  CHECK_FALSE(addressAllowed("localhost:1234"));
  CHECK_FALSE(addressAllowed("https://a b.com"));
  CHECK_FALSE(isThisComputer("http://127.0.0.1.example.com"));
  Service a, b;
  b.kind = Service::Compatible;
  b.address = "https://other.example/v1";
  CHECK(a.keyName() != b.keyName());
}

TEST_CASE("AI panel: with steel about, the assistant is told how to work on it, and what not to claim") {
  Setup s;
  s.chat.service = {Service::Compatible, "http://localhost:11434/v1/", "some-model", "", true};
  auto reply = [] { return HttpReply{200, json{{"choices", json::array({{{"message", {{"role", "assistant"}, {"content", "Ok."}}}}})}}.dump(), ""}; };
  s.replies = {reply(), reply()};
  bool steel = false;
  s.chat.hasSteel = [&] { return steel; };
  s.chat.say("hello");
  s.run();
  CHECK(s.body(0)["messages"][0]["content"].get<std::string>().find("steel.check()") == std::string::npos);
  steel = true;
  s.chat.say("connect the beams");
  s.run();
  const std::string told = s.body(1)["messages"][0]["content"].get<std::string>();
  CHECK(told.find("steel.check()") != std::string::npos);
  CHECK(told.find("an engineer must check") != std::string::npos);
}
