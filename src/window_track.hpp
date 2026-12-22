#pragma once

#include <vector>

namespace wraith {

// Client area of a window in virtual screen pixels.
struct WindowRect {
    bool valid = false;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct WindowCandidate {
    bool visible = false;
    bool minimized = false;
    WindowRect rect{};
};

// Picks the largest visible, non-minimized window with a real client area.
// Returns an invalid rect when nothing qualifies.
inline WindowRect pick_game_window(const std::vector<WindowCandidate>& windows) {
    WindowRect best{};
    long long best_area = 0;
    for (const auto& c : windows) {
        if (!c.visible || c.minimized || !c.rect.valid) continue;
        if (c.rect.w < 64 || c.rect.h < 64) continue;
        const long long area = static_cast<long long>(c.rect.w) * c.rect.h;
        if (area > best_area) {
            best_area = area;
            best = c.rect;
        }
    }
    return best;
}

// The game view in virtual screen pixels. Uses the game window when known,
// else the primary monitor at (0, 0).
struct Viewport {
    int x = 0;
    int y = 0;
    int w = 1920;
    int h = 1080;
};

inline Viewport choose_viewport(const WindowRect& game, int primary_w, int primary_h) {
    if (game.valid && game.w > 0 && game.h > 0) {
        return Viewport{game.x, game.y, game.w, game.h};
    }
    return Viewport{0, 0, primary_w > 0 ? primary_w : 1920, primary_h > 0 ? primary_h : 1080};
}

}  // namespace wraith
