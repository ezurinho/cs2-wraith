#pragma once

#include <algorithm>
#include <cstdint>

namespace wraith {

// Decides when the reader posts a frame to the UI thread. Frames that arrive
// between posts are coalesced into the latest snapshot. The next post time
// moves forward by one interval from the last due time, so a 120 Hz reader
// with render_fps 90 posts about 90 times a second instead of every other
// frame. A long stall resyncs instead of posting a burst.
struct FramePacer {
    int64_t next_us = 0;
    bool started = false;

    bool due(int64_t now_us, int fps) {
        const int clamped = std::clamp(fps, 1, 1000);
        const int64_t interval = 1000000 / clamped;
        if (!started) {
            started = true;
            next_us = now_us + interval;
            return true;
        }
        if (now_us < next_us) return false;
        if (now_us - next_us > interval * 4) {
            next_us = now_us + interval;
        } else {
            next_us += interval;
        }
        return true;
    }
};

}  // namespace wraith
