#pragma once

#include <cstdint>
#include <string>

#include "config.hpp"

namespace wraith {

// 1.6.0: short message in the header for a few seconds, for example
// "offsets reloaded" after F9. Pure state so the selftest can check it.
struct Toast {
    std::wstring text;
    Rgba color{255, 255, 255, 235};
    int64_t until_ms = 0;

    void show(const std::wstring& msg, Rgba c, int64_t now_ms, int duration_ms = 2500) {
        text = msg;
        color = c;
        until_ms = now_ms + (duration_ms > 0 ? duration_ms : 0);
    }

    bool active(int64_t now_ms) const { return !text.empty() && now_ms < until_ms; }

    void clear() {
        text.clear();
        until_ms = 0;
    }
};

}  // namespace wraith
