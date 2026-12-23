#pragma once
// Fingers on the screen as a mouse: one finger is the left button, two slide and zoom, three turn.
// Windows leaves this to the program, and otherwise takes a finger's or a pen's drag for scrolling.
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>

namespace ak::app {

class Fingers {
 public:
  enum class Button { Left, Middle, Right };
  std::function<void(int x, int y)> move;
  std::function<void(Button, bool down, int x, int y)> button;
  std::function<void(int steps)> wheel;      // 120 to a step, as Windows counts
  int slack = 8;                             // pixels a finger may tremble
  double longPress = 0.6;                    // seconds; a still finger that long is a right click

  void down(std::uint32_t id, int x, int y, double now) {
    const bool fresh = on_.empty();
    on_[id] = {x, y};
    if (fresh) {
      mode_ = Mode::Waiting, since_ = now, startX_ = x, startY_ = y;
      move(x, y);
      return;
    }
    // More fingers: what the first one was doing ends, and the hand slides, zooms or turns.
    if (mode_ == Mode::Drag) button(Button::Left, false, lastX_, lastY_);
    if (mode_ == Mode::Slide && held_) button(hand_, false, lastX_, lastY_);
    held_ = false;
    mode_ = Mode::Slide;
    hand_ = on_.size() >= 3 ? Button::Right : Button::Middle;
    centre(startX_, startY_);
    spread_ = spread();
    move(lastX_ = startX_, lastY_ = startY_);
  }

  void drag(std::uint32_t id, int x, int y) {
    const auto it = on_.find(id);
    if (it == on_.end()) return;
    it->second = {x, y};
    if (mode_ == Mode::Waiting && far(x, y)) {
      mode_ = Mode::Drag;
      button(Button::Left, true, startX_, startY_);
    }
    if (mode_ == Mode::Drag) return void(move(lastX_ = x, lastY_ = y));
    if (mode_ != Mode::Slide) return;
    int cx, cy;
    centre(cx, cy);
    if (!held_ && far(cx, cy)) held_ = true, button(hand_, true, startX_, startY_);
    if (held_) move(lastX_ = cx, lastY_ = cy);
    if (hand_ == Button::Right) return;
    // Fingers a tenth further apart: one step in.
    const double s = spread();
    if (spread_ > 1 && s > 1) {
      const int steps = int(std::log(s / spread_) / std::log(1.1) * 120);
      if (std::abs(steps) >= 30) wheel(steps), spread_ = s;
    }
  }

  void up(std::uint32_t id, int x, int y, double now) {
    if (!on_.count(id)) return;
    if (mode_ == Mode::Drag) {
      move(x, y);
      button(Button::Left, false, x, y);
    } else if (mode_ == Mode::Waiting) {
      const Button b = now - since_ > longPress ? Button::Right : Button::Left;
      button(b, true, startX_, startY_), button(b, false, startX_, startY_);
    } else if (mode_ == Mode::Slide && held_) {
      button(hand_, false, lastX_, lastY_);
      held_ = false;
    }
    on_.erase(id);
    mode_ = on_.empty() ? Mode::None : Mode::Done;   // the fingers still down mean nothing until all are up
  }

  // The system took the fingers away.
  void cancel(std::uint32_t id) {
    if (mode_ == Mode::Waiting) mode_ = Mode::Done;
    up(id, lastX_, lastY_, 0);
  }

 private:
  enum class Mode { None, Waiting, Drag, Slide, Done } mode_ = Mode::None;
  struct At { int x, y; };
  std::map<std::uint32_t, At> on_;
  Button hand_ = Button::Middle;
  bool held_ = false;
  double since_ = 0, spread_ = 0;
  int startX_ = 0, startY_ = 0, lastX_ = 0, lastY_ = 0;

  bool far(int x, int y) const { return std::abs(x - startX_) + std::abs(y - startY_) > slack; }
  void centre(int& x, int& y) const {
    long sx = 0, sy = 0;
    for (auto& [i, p] : on_) sx += p.x, sy += p.y;
    x = int(sx / long(on_.size())), y = int(sy / long(on_.size()));
  }
  double spread() const {
    int cx, cy;
    centre(cx, cy);
    double s = 0;
    for (auto& [i, p] : on_) s += std::hypot(p.x - cx, p.y - cy);
    return s / double(on_.size());
  }
};

}  // namespace ak::app
