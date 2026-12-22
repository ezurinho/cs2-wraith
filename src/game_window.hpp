#pragma once

#include <cstdint>

#include "window_track.hpp"

namespace wraith {

// Finds the main visible window of the process and returns its client area
// in virtual screen pixels. Invalid when the process has no usable window.
WindowRect find_game_window(uint32_t pid);

}  // namespace wraith
