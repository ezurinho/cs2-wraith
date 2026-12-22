#pragma once

#include <array>

#include "entities.hpp"

namespace wraith {

// 1.1.0: tracks the per-player shots_fired delta across frames. Keyed by
// PlayerEsp::index (the controller slot), not by array position, so a player
// dying and shifting the list does not inherit another player's counter.
// A rising count lights the dot for that frame; an equal or lower count
// (new round / respawn) clears it, and players absent from the frame reset.
inline void update_firing_state(Snapshot& snap, std::array<int, kMaxPlayers>& last_shots) {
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
            p.firing = false;
            continue;
        }
        p.firing = last_shots[idx] >= 0 && p.shots_fired > last_shots[idx];
        last_shots[idx] = p.shots_fired;
    }
    for (int idx = 0; idx < kMaxPlayers; ++idx) {
        if (!seen[idx]) last_shots[idx] = -1;
    }
}

}  // namespace wraith
