#pragma once

#include <array>

#include "entities.hpp"

namespace wraith {

// 1.1.0: tracks the per-player shots_fired delta across frames. Keyed by
// PlayerEsp::index (the controller slot), not by array position, so a player
// dying and shifting the list does not inherit another player's counter.
// A rising count lights the dot; an equal count keeps a latched transition
// alive until the rendered frame consumes it (so coalescing frames never
// drops a shot); a lower count (new round / respawn), an unknown counter or
// an absent player resets both the baseline and the latch.
struct FiringTracker {
    std::array<int, kMaxPlayers> last_shots{};
    std::array<bool, kMaxPlayers> pending{};

    FiringTracker() {
        last_shots.fill(-1);
        pending.fill(false);
    }

    void update(Snapshot& snap) {
        std::array<bool, kMaxPlayers> seen{};
        for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
            PlayerEsp& p = snap.players[i];
            const int idx = p.index;
            if (idx < 0 || idx >= kMaxPlayers) {
                p.firing = false;
                continue;
            }
            seen[idx] = true;
            if (p.shots_fired < 0) {
                last_shots[idx] = -1;
                pending[idx] = false;
                p.firing = false;
                continue;
            }
            const int prev = last_shots[idx];
            if (prev >= 0 && p.shots_fired < prev) pending[idx] = false;
            if (prev >= 0 && p.shots_fired > prev) pending[idx] = true;
            last_shots[idx] = p.shots_fired;
            p.firing = pending[idx];
        }
        for (int idx = 0; idx < kMaxPlayers; ++idx) {
            if (!seen[idx]) {
                last_shots[idx] = -1;
                pending[idx] = false;
            }
        }
    }

    // Called once the snapshot carrying the flags is actually rendered.
    void consume() { pending.fill(false); }
};

}  // namespace wraith
