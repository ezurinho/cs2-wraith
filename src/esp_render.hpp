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
    // Game view in pixels: the CS2 client area, or the primary monitor when
    // no game window is found. The caller moves the Graphics origin so (0, 0)
    // is the top-left corner of the game view.
    float width = 1920.0f;
    float height = 1080.0f;
    float dt = 0.0f;
    bool draw_header = true;
    std::wstring_view status;
    Rgba status_color{255, 205, 74, 220};
    // 1.3.0: auto-update note and the install hotkey cap in the header.
    // 1.4.0: the same slot shows a config reload error in red.
    // 1.26.0: own the text so a temporary string never dangles.
    std::wstring update_note;
    Rgba note_color{111, 211, 255, 235};
    bool update_ready = false;
    float fps = 0.0f;  // 1.38.0: overlay FPS for the header
    // 1.46.0: repo agent one-line status under the header (Advanced mode).
    std::wstring agent_line;
};

// 1.5.0: GDI+ fonts kept alive across frames. Building a Font object is slow,
// so the overlay and the preview create this once and pass it to every frame.
struct RenderFonts {
    // 1.43.0: slightly bigger text for easier reading.
    Gdiplus::Font brand{L"Bahnschrift", 14.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font name{L"Segoe UI", 13.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font small_font{L"Segoe UI", 11.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font chip{L"Segoe UI", 10.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font header{L"Segoe UI", 12.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font key{L"Segoe UI", 10.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font mono{L"Consolas", 10.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font bomb_label{L"Bahnschrift", 13.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font bomb_time{L"Consolas", 22.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
    Gdiplus::Font banner{L"Bahnschrift", 30.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel};
};

// Draws the ESP scene (players, bomb card, header) into `g` and moves `anim`
// forward by options.dt. Used by the live overlay and the preview tool.
void render_scene(Gdiplus::Graphics& g, const Snapshot& snap, const Config& cfg,
                  EspAnimator& anim, const RenderOptions& opt, const RenderFonts& fonts);

}  // namespace wraith
