// The way of a view from one scene to the next.
#pragma once

#include <akriti/render/camera.hpp>

namespace ak::app {

// `t` from 0 at `a` to 1 at `b`.
render::Camera cameraBetween(const render::Camera& a, const render::Camera& b, double t);

}  // namespace ak::app
