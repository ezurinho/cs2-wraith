#pragma once

#include <windows.h>

#include <objidl.h>
#include <gdiplus.h>

#include <string_view>

#include "config.hpp"
#include "entities.hpp"
#include "esp_style.hpp"

namespace wraith {

struct RenderOptions {
    // Game view in primary-screen pixels. The caller moves the Graphics
    // origin so (0, 0) is the top-left corner of the main monitor.
    float width = 1920.0f;
    float height = 1080.0f;
    float dt = 0.0f;
    bool draw_header = true;
    std::wstring_view status;
    Rgba status_color{255, 205, 74, 220};
    // 1.3.0: auto-update note and the install hotkey cap in the header.
    std::wstring_view update_note;
    bool update_ready = false;
};

// Draws the ESP scene (players, bomb card, header) into `g` and moves `anim`
// forward by options.dt. Used by the live overlay and the preview tool.
void render_scene(Gdiplus::Graphics& g, const Snapshot& snap, const Config& cfg,
                  EspAnimator& anim, const RenderOptions& opt);

}  // namespace wraith
