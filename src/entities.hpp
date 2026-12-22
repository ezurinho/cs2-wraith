#pragma once

#include <cstdint>

#include "math.hpp"
#include "offsets.hpp"
#include "process.hpp"
#include "window_track.hpp"

namespace wraith {

constexpr int kMaxPlayers = 64;
constexpr int kBoneCount = 24;

struct PlayerEsp {
    int index = 0;
    bool teammate = false;
    bool spotted = false;
    bool defusing = false;
    bool flashed = false;   // 1.1.0: flash duration above 0
    bool scoped = false;    // 1.1.0: m_bIsScoped
    int shots_fired = -1;   // 1.1.0: -1 when the offsets do not carry it
    bool firing = false;    // 1.1.0: set by update_firing_state from the shots delta
    bool reloading = false; // 1.4.0: active weapon m_bInReload

    bool has_bones = false;
    int health = 0;
    int armor = 0;
    int team = 0;
    int money = 0;
    int ping = 0;
    int clip = -1;
    uint16_t weapon_id = 0;
    char name[48]{};
    char weapon[28]{};
    Vec3 origin{};
    Vec3 head{};
    Vec3 bones[kBoneCount]{};
};

struct BombEsp {
    bool valid = false;
    bool ticking = false;
    bool being_defused = false;
    bool defused = false;         // 1.4.0: m_bBombDefused
    int site = 0;
    float blow_time = 0.0f;
    float defuse_countdown = 0.0f;
    float timer_length = 40.0f;   // 1.4.0: m_flTimerLength (mp_c4timer)
    float defuse_length = 10.0f;  // 1.4.0: m_flDefuseLength (5 with kit, 10 without)
    Vec3 origin{};
};

struct Snapshot {
    bool in_game = false;
    ViewMatrix view{};
    float curtime = 0.0f;
    Vec3 local_origin{};
    bool has_local = false;
    int local_team = 0;
    WindowRect window{};  // 1.4.0: CS2 client area in virtual screen pixels
    BombEsp bomb{};
    PlayerEsp players[kMaxPlayers]{};
    int player_count = 0;
};

// Address of entity slot `idx` in the chunked entity list. The chunk size is
// derived from entityChunkShift instead of assuming 512 slots per chunk.
inline uintptr_t entity_entry(uintptr_t entity_list, const Offsets& off, uint32_t idx) {
    const uint32_t mask = (1u << off.entityChunkShift) - 1u;
    const uintptr_t chunk = entity_list + off.entityListStart +
                            static_cast<uintptr_t>(off.entityChunkStride) * (idx >> off.entityChunkShift);
    return chunk + static_cast<uintptr_t>(off.entityStride) * (idx & mask);
}

// One pass over the entity list. Returns false when the player is not in a
// match yet; `out` is cleared in that case so nothing stale is drawn.
bool read_frame(const Process& proc, uintptr_t client, const Offsets& off, Snapshot& out);

// Item definition index -> short weapon name ("AK-47", "AWP", ...).
const char* weapon_name(uint16_t def_index);

}  // namespace wraith
