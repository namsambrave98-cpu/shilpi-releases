// How a pen's pressure becomes the strength of a brush. No window code, so that it can be tested anywhere.
#pragma once
#include <algorithm>
#include <cmath>

namespace ak::app {

// softness 0 .. 100: at 100 a light touch already gives nearly all, at 0 only a hard press does.
inline float penStrength(float pressure, float softness) {
  const float bend = std::pow(2.0f, (50 - std::clamp(softness, 0.0f, 100.0f)) / 33 - 0.6f);
  return 0.02f + 0.98f * std::pow(std::clamp(pressure, 0.0f, 1.0f), bend);
}

// The pressure along one stroke. It is read once a frame, while many stamps can be due since the last one.
struct PenStroke {
  float from = 1, to = 1;            // at the last stamp put down, and now
  float most = 0;                    // so far in this stroke
  void begin(float now) { from = to = now, most = now; }
  void read(float now) { to = now, most = std::max(most, now); }
  // A stamp `part` (0 .. 1) of the way from the last one to where the pen is now.
  float step(float part) { return from += (to - from) * std::clamp(part, 0.0f, 1.0f); }
};

// Which driver tells the pressure of a stroke that began as a plain mouse press. Tablets that do not go through
// Windows Ink send mouse messages, and their pressure comes beside them (Wintab).
struct TabletPen {
  bool near_ = false, eraser = false, stroke = false;
  float pressure = 0;
  long long at = -1000000;           // when it was last heard of, in milliseconds
  void packet(float p, bool turned, bool close, long long now) {
    at = now, near_ = close, eraser = turned, pressure = close ? std::clamp(p, 0.0f, 1.0f) : 0;
  }
  void left() { near_ = false; }
  // The left button went down: the pen's, if it was heard of just now; else a mouse beside the tablet.
  void press(long long now) { stroke = near_ && now - at < 250; }
};

}  // namespace ak::app
