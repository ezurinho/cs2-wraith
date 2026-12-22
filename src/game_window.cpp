#include "game_window.hpp"

#include <windows.h>

#include <vector>

namespace wraith {
namespace {

struct EnumCtx {
    uint32_t pid = 0;
    std::vector<WindowCandidate> windows;
};

BOOL CALLBACK enum_window(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;

    WindowCandidate c{};
    c.visible = IsWindowVisible(hwnd) != FALSE;
    c.minimized = IsIconic(hwnd) != FALSE;
    RECT rc{};
    if (GetClientRect(hwnd, &rc)) {
        POINT origin{0, 0};
        if (ClientToScreen(hwnd, &origin)) {
            c.rect.valid = true;
            c.rect.x = origin.x;
            c.rect.y = origin.y;
            c.rect.w = static_cast<int>(rc.right - rc.left);
            c.rect.h = static_cast<int>(rc.bottom - rc.top);
        }
    }
    ctx->windows.push_back(c);
    return TRUE;
}

}  // namespace

WindowRect find_game_window(uint32_t pid) {
    if (pid == 0) return WindowRect{};
    EnumCtx ctx;
    ctx.pid = pid;
    EnumWindows(&enum_window, reinterpret_cast<LPARAM>(&ctx));
    return pick_game_window(ctx.windows);
}

}  // namespace wraith
