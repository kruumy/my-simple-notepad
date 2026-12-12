#pragma once

// constants shared by the portable ui code and the platform layers
#include "imgui.h"

namespace simple_notepad
{
    constexpr float BASE_FONT_SIZE = 16.0f;
    constexpr float EDITOR_FONT_SIZE = 17.0f;
    constexpr float MIN_WINDOW_WIDTH = 480.0f; // unscaled pixels
    constexpr float MIN_WINDOW_HEIGHT = 300.0f;
    constexpr ImVec4 CLEAR_COLOR{0.122f, 0.122f, 0.122f, 1.0f};
} // namespace simple_notepad
